#include "DrumSeparator.h"
#include <juce_dsp/juce_dsp.h>
#include <thread>

#if KITNAP_HAS_ONNX
 #include <onnxruntime_c_api.h>
 #include "ModelCipher.h"
 #include "ModelKey.h"
#endif
#if JUCE_MAC
 #include <sys/sysctl.h>
#endif

namespace kitnap
{
namespace
{
// The two models: the drum stem out of a full mix, and the drum stem into its parts.
struct ModelSpec
{
    const char* name;
    int fftOrder, hop;
};
const ModelSpec drumsModel { "kitnap_drums_4stem", 11, 441 }; // ZFTurbo's 4-stem BS-RoFormer, drums only
const ModelSpec splitModel { "kitnap_drumsep5", 11, 512 }; // KITNAP drum split (MDX23C)

juce::Array<juce::File> searchFolders()
{
    const auto binaryFolder = juce::File::getSpecialLocation (juce::File::currentExecutableFile).getParentDirectory();
    const auto user = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
    const auto common = juce::File::getSpecialLocation (juce::File::commonApplicationDataDirectory);
    // Next to the binary (inside the plugin bundle), then the shared folder the installer fills
    // (C:\ProgramData\KITNAP, /Library/Application Support/KITNAP, ~/.config/KITNAP).
    return { binaryFolder.getChildFile ("Resources"),
             binaryFolder.getParentDirectory().getChildFile ("Resources"),
             binaryFolder,
             common.getChildFile ("KITNAP"),
             common.getChildFile ("Application Support/KITNAP"),
             user.getChildFile ("KITNAP"),
             user.getChildFile ("Application Support/KITNAP") };
}

juce::File findFile (const juce::String& pattern)
{
    for (auto& folder : searchFolders())
        if (folder.isDirectory())
            for (auto& f : folder.findChildFiles (juce::File::findFiles, false, pattern))
                return f;
    return {};
}

// The encrypted model the installers ship (.kitnap, see ModelCipher.h), or else a plain ONNX file (a
// self-built or newly trained model).
juce::File findModel (const ModelSpec& spec)
{
    if (auto packed = findFile (juce::String (spec.name) + ".kitnap"); packed.existsAsFile())
        return packed;
    return findFile (juce::String (spec.name) + ".onnx");
}

// Where the last model ran (for the tests and diagnostics).
juce::SpinLock backendLock;
juce::String lastBackend;
[[maybe_unused]] void setBackend (const juce::String& name)
{
    const juce::SpinLock::ScopedLockType lock (backendLock);
    lastBackend = name;
}

#if KITNAP_HAS_ONNX
juce::File findRuntimeLibrary() { return findFile (KITNAP_ORT_LIBRARY_NAME); }

// Loads ONNX Runtime once per process and keeps it loaded (unloading it while a host runs is asking for trouble).
class Runtime
{
public:
    static Runtime& get()
    {
        static Runtime instance;
        return instance;
    }

    const OrtApi* api = nullptr;
    OrtEnv* env = nullptr;
    juce::String error;

private:
    Runtime()
    {
        const auto libraryFile = findRuntimeLibrary();
        if (! libraryFile.existsAsFile())
        {
            error = "ONNX Runtime not found";
            return;
        }
        if (! library.open (libraryFile.getFullPathName()))
        {
            error = "ONNX Runtime couldn't be loaded";
            return;
        }

        using GetApiBase = const OrtApiBase* (ORT_API_CALL*) ();
        auto getApiBase = (GetApiBase) library.getFunction ("OrtGetApiBase");
        if (getApiBase == nullptr || (api = getApiBase()->GetApi (ORT_API_VERSION)) == nullptr)
        {
            error = "ONNX Runtime version is too old";
            api = nullptr;
            return;
        }

        // KITNAP_ORT_LOG=1 in the environment shows ONNX Runtime's details, such as how much of a
        // model Core ML takes on.
        const auto logLevel = juce::SystemStats::getEnvironmentVariable ("KITNAP_ORT_LOG", {}).isNotEmpty()
                                  ? ORT_LOGGING_LEVEL_INFO : ORT_LOGGING_LEVEL_WARNING;
        if (auto* status = api->CreateEnv (logLevel, "KITNAP", &env))
        {
            error = api->GetErrorMessage (status);
            api->ReleaseStatus (status);
            api = nullptr;
        }
    }

    juce::DynamicLibrary library;
};

// How many threads the models run on: one per performance core. Efficiency cores (Apple Silicon)
// and hyper-threads only slow it down, since every thread waits for the slowest one at each step.
// The number of threads doesn't change the result.
int inferenceThreads()
{
   #if JUCE_MAC
    int performanceCores = 0;
    size_t size = sizeof (performanceCores);
    if (sysctlbyname ("hw.perflevel0.physicalcpu", &performanceCores, &size, nullptr, 0) == 0 && performanceCores > 0)
        return performanceCores;
   #endif
    return std::max (1, juce::SystemStats::getNumPhysicalCpus());
}

// Turns an OrtStatus into an error string, releasing it.
bool failed (const OrtApi* api, OrtStatus* status, juce::String& error)
{
    if (status == nullptr)
        return false;
    error = api->GetErrorMessage (status);
    api->ReleaseStatus (status);
    return true;
}

//==============================================================================
// STFT matching torch.stft / torch.istft with center=True and a periodic Hann window,
// which is what MDX-Net and RoFormer models are trained with.
//
// Tensor layouts: MDX-Net style [4][dimF][dimT] (ch0 re, ch0 im, ch1 re, ch1 im), or with
// `complexLast` RoFormer style [2][dimF][dimT][2] (channel, bin, frame, re/im).
class Spectrogram
{
public:
    Spectrogram (int fftOrder, int hopSize, int numFreqBins, int numFrames, bool complexLastLayout = false)
        : fftSize (1 << fftOrder), hop (hopSize), complexLast (complexLastLayout),
          dimF (numFreqBins), dimT (numFrames), binsF ((size_t) numFreqBins), framesT ((size_t) numFrames), fft (fftOrder)
    {
        window.resize ((size_t) fftSize);
        for (int i = 0; i < fftSize; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) fftSize);
        scratch.resize ((size_t) fftSize * 2);
    }

    int chunkLength() const { return hop * (dimT - 1); }

    // Where the real part of (channel, bin, frame) lives in a tensor; the imaginary part is at + imagOffset().
    size_t index (int ch, size_t f, int t) const
    {
        return complexLast ? (((size_t) ch * binsF + f) * framesT + (size_t) t) * 2
                           : (size_t) (2 * ch) * binsF * framesT + f * framesT + (size_t) t;
    }
    size_t imagOffset() const { return complexLast ? 1 : binsF * framesT; }

    // audio: chunkLength() samples per channel -> tensor (see the layouts above).
    void forward (const float* const* audio, std::vector<float>& tensor)
    {
        const int length = chunkLength();
        const int half = fftSize / 2;
        tensor.assign (4 * binsF * framesT, 0.0f);

        for (int ch = 0; ch < 2; ++ch)
            for (int t = 0; t < dimT; ++t)
            {
                std::fill (scratch.begin(), scratch.end(), 0.0f);
                for (int i = 0; i < fftSize; ++i)
                {
                    // Reflect padding at both ends, like torch's center=True.
                    int idx = t * hop + i - half;
                    if (idx < 0) idx = -idx;
                    if (idx >= length) idx = 2 * (length - 1) - idx;
                    scratch[(size_t) i] = audio[ch][juce::jlimit (0, length - 1, idx)] * window[(size_t) i];
                }
                fft.performRealOnlyForwardTransform (scratch.data(), true);

                for (size_t f = 0; f < binsF; ++f)
                {
                    const auto i = index (ch, f, t);
                    tensor[i] = scratch[f * 2];
                    tensor[i + imagOffset()] = scratch[f * 2 + 1];
                }
            }
    }

    // tensor (see the layouts above) -> chunkLength() samples per channel (bins above dimF are zero).
    void inverse (const float* tensor, std::vector<float> (&audio)[2])
    {
        const int length = chunkLength();
        const int total = fftSize + hop * (dimT - 1);
        std::vector<float> sum ((size_t) total), norm ((size_t) total);

        for (int ch = 0; ch < 2; ++ch)
        {
            std::fill (sum.begin(), sum.end(), 0.0f);
            std::fill (norm.begin(), norm.end(), 0.0f);
            for (int t = 0; t < dimT; ++t)
            {
                std::fill (scratch.begin(), scratch.end(), 0.0f);
                for (size_t f = 0; f < binsF; ++f)
                {
                    const auto i = index (ch, f, t);
                    scratch[f * 2] = tensor[i];
                    scratch[f * 2 + 1] = tensor[i + imagOffset()];
                }
                fft.performRealOnlyInverseTransform (scratch.data());

                for (int i = 0; i < fftSize; ++i)
                {
                    sum[(size_t) (t * hop + i)] += scratch[(size_t) i] * window[(size_t) i];
                    norm[(size_t) (t * hop + i)] += window[(size_t) i] * window[(size_t) i];
                }
            }

            audio[ch].resize ((size_t) length);
            for (int i = 0; i < length; ++i)
            {
                const size_t j = (size_t) (i + fftSize / 2);
                audio[ch][(size_t) i] = norm[j] > 1e-8f ? sum[j] / norm[j] : 0.0f;
            }
        }
    }

    const int fftSize, hop;

private:
    bool complexLast;
    int dimF, dimT;
    size_t binsF, framesT; // the same, for indexing
    juce::dsp::FFT fft;
    std::vector<float> window, scratch;
};

// Everything for one separation run; releases all ONNX objects on destruction.
struct Session
{
    explicit Session (const OrtApi* a) : api (a) {}
    ~Session() { release(); }

    void release()
    {
        if (inputName != nullptr) ignore (api->AllocatorFree (allocator, inputName));
        if (outputName != nullptr) ignore (api->AllocatorFree (allocator, outputName));
        if (memoryInfo != nullptr) api->ReleaseMemoryInfo (memoryInfo);
        if (session != nullptr) api->ReleaseSession (session);
        if (options != nullptr) api->ReleaseSessionOptions (options);
        inputName = outputName = nullptr;
        memoryInfo = nullptr;
        session = nullptr;
        options = nullptr;
    }

    void ignore (OrtStatus* status) const
    {
        if (status != nullptr)
            api->ReleaseStatus (status);
    }

    const OrtApi* api;
    OrtSessionOptions* options = nullptr;
    OrtSession* session = nullptr;
    OrtMemoryInfo* memoryInfo = nullptr;
    OrtAllocator* allocator = nullptr;
    char* inputName = nullptr;
    char* outputName = nullptr;
    std::vector<int64_t> inputDims, outputDims;
    size_t inputSize = 0, outputSize = 0; // floats per run

    bool onGpu = false;
    DrumSeparator::Stopper* stopper = nullptr; // ends a run from another thread

    // On a Mac the models can run on the GPU through Core ML, in 32-bit floats like on the CPU (the
    // Neural Engine would only do 16 bits). Whether that's faster depends on the Mac and the model,
    // so the first time both are timed and the faster one is remembered (see gpuIsFaster). If Core
    // ML can't be used, everything runs on the CPU. In the environment, KITNAP_CPU_ONLY=1 forces the
    // CPU and KITNAP_FORCE_GPU=1 the GPU.
    bool open (OrtEnv* env, const juce::File& model, [[maybe_unused]] bool allowGpu, juce::String& error)
    {
       #if JUCE_MAC
        juce::String choice;
        if (allowGpu && juce::SystemStats::getEnvironmentVariable ("KITNAP_CPU_ONLY", {}).isEmpty()
            && gpuIsFaster (env, model, choice))
        {
            if (openWith (env, model, true, error))
            {
                onGpu = true;
                setBackend ("Core ML (GPU)" + choice);
                return true;
            }
            DBG ("KITNAP: Core ML unavailable (" << error << "), using the CPU");
            release();
            error = {};
        }
        setBackend ("CPU" + choice);
       #else
        setBackend ("CPU");
       #endif
        return openWith (env, model, false, error);
    }

    bool openWith (OrtEnv* env, const juce::File& model, [[maybe_unused]] bool coreML, juce::String& error)
    {
        if (failed (api, api->CreateSessionOptions (&options), error)) return false;
        if (failed (api, api->SetIntraOpNumThreads (options, inferenceThreads()), error)) return false;
        if (failed (api, api->SetSessionGraphOptimizationLevel (options, ORT_ENABLE_ALL), error)) return false;
        // Planning all buffers ahead keeps every intermediate tensor alive at once; for attention
        // models that alone is gigabytes.
        if (failed (api, api->DisableMemPattern (options), error)) return false;

       #if JUCE_MAC
        if (coreML)
        {
            // Core ML compiles the model the first time; it's kept in the cache folder after that.
            const auto cache = coreMLCacheFolder (model).getFullPathName();
            const char* keys[] { "ModelFormat", "MLComputeUnits", "RequireStaticInputShapes", "ModelCacheDirectory" };
            const char* values[] { "MLProgram", "CPUAndGPU", "1", cache.toRawUTF8() };
            if (failed (api, api->SessionOptionsAppendExecutionProvider (options, "CoreML", keys, values, 4), error))
                return false;
        }
       #endif

        if (model.hasFileExtension ("kitnap"))
        {
            // Decrypted in memory only; the copy is wiped once ONNX Runtime has read it.
            juce::MemoryBlock data;
            if (! model.loadFileAsData (data))
            {
                error = "Can't read " + model.getFileName();
                return false;
            }
            unsigned char key[32];
            modelkey::get (key);
            size_t size = 0;
            const bool opened = modelcipher::decrypt ((uint8_t*) data.getData(), data.getSize(), key, size);
            std::fill (std::begin (key), std::end (key), (unsigned char) 0);
            if (! opened)
            {
                error = "The AI model files don't belong to this version of KITNAP: install KITNAP again, with its AI models";
                return false;
            }
            const bool created = ! failed (api, api->CreateSessionFromArray (env, (const char*) data.getData() + modelcipher::headerSize,
                                                                            size, options, &session), error);
            data.fillWith (0);
            if (! created)
                return false;
        }
        else
        {
           #if JUCE_WINDOWS
            const auto path = model.getFullPathName().toWideCharPointer();
           #else
            const auto path = model.getFullPathName().toRawUTF8();
           #endif
            if (failed (api, api->CreateSession (env, path, options, &session), error)) return false;
        }
        if (failed (api, api->GetAllocatorWithDefaultOptions (&allocator), error)) return false;
        if (failed (api, api->SessionGetInputName (session, 0, allocator, &inputName), error)) return false;
        if (failed (api, api->SessionGetOutputName (session, 0, allocator, &outputName), error)) return false;
        if (failed (api, api->CreateCpuMemoryInfo (OrtArenaAllocator, OrtMemTypeDefault, &memoryInfo), error)) return false;

        auto shapeOf = [&] (bool input, std::vector<int64_t>& dims, size_t& size)
        {
            OrtTypeInfo* typeInfo = nullptr;
            if (failed (api, input ? api->SessionGetInputTypeInfo (session, 0, &typeInfo)
                                   : api->SessionGetOutputTypeInfo (session, 0, &typeInfo), error))
                return false;
            const OrtTensorTypeAndShapeInfo* tensorInfo = nullptr;
            size_t numDims = 0;
            bool ok = ! failed (api, api->CastTypeInfoToTensorInfo (typeInfo, &tensorInfo), error) && tensorInfo != nullptr
                   && ! failed (api, api->GetDimensionsCount (tensorInfo, &numDims), error) && numDims > 0 && numDims <= 8;
            if (ok)
            {
                dims.assign (numDims, 0);
                ok = ! failed (api, api->GetDimensions (tensorInfo, dims.data(), numDims), error);
            }
            api->ReleaseTypeInfo (typeInfo);
            if (! ok)
                return false;
            dims[0] = 1; // batch
            size = 1;
            for (auto d : dims)
            {
                if (d <= 0)
                    return false;
                size *= (size_t) d;
            }
            return true;
        };
        if (! shapeOf (true, inputDims, inputSize) || ! shapeOf (false, outputDims, outputSize))
        {
            if (error.isEmpty())
                error = "Unexpected separation model format";
            return false;
        }
        return true;
    }

   #if JUCE_MAC
    // Times one run of the model on the GPU and one on the CPU (on silence: the time doesn't depend
    // on what's in it), once per model version, and remembers the answer in the Core ML cache
    // folder. `details` gets the timings for the tests.
    bool gpuIsFaster (OrtEnv* env, const juce::File& model, juce::String& details)
    {
        if (juce::SystemStats::getEnvironmentVariable ("KITNAP_FORCE_GPU", {}).isNotEmpty())
            return true;

        const auto record = coreMLCacheFolder (model).getChildFile ("faster.txt");
        auto words = juce::StringArray::fromTokens (record.loadFileAsString(), true);
        if (words.size() != 3)
        {
            // Seconds per run, or -1 if it failed. Core ML's first run includes its warm-up.
            auto timeRuns = [&] (bool gpu, int runs)
            {
                Session test (api);
                test.stopper = stopper;
                juce::String ignored;
                if (! test.openWith (env, model, gpu, ignored))
                    return -1.0;
                std::vector<float> input (test.inputSize, 0.0f), output;
                double best = -1.0;
                for (int i = 0; i < runs; ++i)
                {
                    const auto start = juce::Time::getMillisecondCounterHiRes();
                    if (! test.run (input, output, ignored))
                        return -1.0;
                    const auto seconds = (juce::Time::getMillisecondCounterHiRes() - start) / 1000.0;
                    best = best < 0.0 ? seconds : std::min (best, seconds);
                }
                return best;
            };
            const auto gpu = timeRuns (true, 2);
            const auto cpu = timeRuns (false, 1);
            if (stopper != nullptr && stopper->stopped())
                return false; // cut short: time it properly next time
            const bool faster = gpu > 0.0 && (cpu < 0.0 || gpu < 0.9 * cpu);
            words = juce::StringArray (juce::String (faster ? "gpu" : "cpu"), juce::String (gpu, 2), juce::String (cpu, 2));
            record.replaceWithText (words.joinIntoString (" "));
        }
        details = " (" + words[1] + " s per chunk on the GPU, " + words[2] + " s on the CPU)";
        return words[0] == "gpu";
    }

    // One folder per model file version (by size and date), so an updated model never runs with
    // the compiled Core ML version of the previous one. Older versions' folders are removed.
    static juce::File coreMLCacheFolder (const juce::File& model)
    {
        const auto root = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Library/Caches/KITNAP/CoreML");
        const auto prefix = model.getFileNameWithoutExtension() + "-";
        const auto folder = root.getChildFile (prefix + juce::String (model.getSize()) + "-"
                                               + juce::String (model.getLastModificationTime().toMilliseconds()));
        for (auto& old : root.findChildFiles (juce::File::findDirectories, false, prefix + "*"))
            if (old != folder)
                old.deleteRecursively();
        folder.createDirectory();
        return folder;
    }
   #endif

    bool run (std::vector<float>& input, std::vector<float>& output, juce::String& error)
    {
        jassert (input.size() == inputSize);
        OrtValue* in = nullptr;
        OrtValue* out = nullptr;
        if (failed (api, api->CreateTensorWithDataAsOrtValue (memoryInfo, input.data(), input.size() * sizeof (float),
                                                              inputDims.data(), inputDims.size(),
                                                              ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &in), error))
            return false;

        // Registered with the stopper, so another thread can end this run.
        OrtRunOptions* runOptions = nullptr;
        if (stopper != nullptr)
        {
            if (failed (api, api->CreateRunOptions (&runOptions), error) || ! stopper->begin (api, runOptions))
            {
                if (runOptions != nullptr)
                    api->ReleaseRunOptions (runOptions);
                api->ReleaseValue (in);
                if (error.isEmpty())
                    error = "Stopped";
                return false;
            }
        }
        const char* inNames[] { inputName };
        const char* outNames[] { outputName };
        const bool ok = ! failed (api, api->Run (session, runOptions, inNames, &in, 1, outNames, 1, &out), error);
        if (runOptions != nullptr)
        {
            stopper->end (runOptions);
            api->ReleaseRunOptions (runOptions);
        }
        api->ReleaseValue (in);
        if (! ok)
            return false;

        float* data = nullptr;
        OrtTensorTypeAndShapeInfo* info = nullptr;
        size_t count = 0;
        const bool gotData = ! failed (api, api->GetTensorMutableData (out, (void**) &data), error) && data != nullptr
                          && ! failed (api, api->GetTensorTypeAndShape (out, &info), error)
                          && ! failed (api, api->GetTensorShapeElementCount (info, &count), error) && count == outputSize;
        if (info != nullptr)
            api->ReleaseTensorTypeAndShapeInfo (info);
        if (gotData)
            output.assign (data, data + count);
        else if (error.isEmpty())
            error = "Unexpected separation model output";
        api->ReleaseValue (out);
        return gotData;
    }
};
#endif

juce::AudioBuffer<float> resample (const juce::AudioBuffer<float>& in, double fromRate, double toRate, int channels)
{
    const double ratio = fromRate / toRate;
    const int outLength = (int) std::ceil (in.getNumSamples() / ratio);
    juce::AudioBuffer<float> out (channels, outLength);
    for (int ch = 0; ch < channels; ++ch)
    {
        const int srcChannel = std::min (ch, in.getNumChannels() - 1);
        if (std::abs (ratio - 1.0) < 1e-9)
        {
            out.copyFrom (ch, 0, in, srcChannel, 0, std::min (outLength, in.getNumSamples()));
            continue;
        }
        juce::WindowedSincInterpolator interpolator;
        interpolator.process (ratio, in.getReadPointer (srcChannel), out.getWritePointer (ch), outLength,
                              in.getNumSamples(), 0);
    }
    return out;
}

#if KITNAP_HAS_ONNX
// Runs a spectrogram model over `audio` (stereo, at the model's rate) in chunks that overlap by
// `overlap` samples and are cross-faded there (a chunk's edges are its least reliable part).
// The song is padded with silence so its start and end are covered like the rest. Returns
// numStems buffers where only the wanted ones are filled (a full song's stems take a lot of
// memory), or an empty vector on failure or cancel.
std::vector<juce::AudioBuffer<float>> runChunked (Session& session, Spectrogram& spectrogram, int numStems,
                                                  const juce::AudioBuffer<float>& audio, int overlap,
                                                  const std::vector<int>& wanted,
                                                  const std::function<void (float)>& progress,
                                                  const std::function<bool()>& shouldCancel,
                                                  juce::String& error)
{
    const int chunk = spectrogram.chunkLength();
    const int length = audio.getNumSamples();
    overlap = juce::jlimit (1, chunk / 2, overlap);
    const int step = chunk - overlap;
    const int border = overlap;
    const int total = border + length + border + chunk;

    std::vector<float> padded[2];
    for (int ch = 0; ch < 2; ++ch)
    {
        const float* src = audio.getReadPointer (std::min (ch, audio.getNumChannels() - 1));
        padded[ch].assign ((size_t) total, 0.0f);
        std::copy (src, src + length, padded[ch].begin() + border);
    }
    std::vector<float> fade ((size_t) chunk, 1.0f);
    for (int i = 0; i < overlap; ++i)
    {
        fade[(size_t) i] = (float) i / (float) std::max (1, overlap - 1);
        fade[(size_t) (chunk - 1 - i)] = fade[(size_t) i];
    }

    std::vector<juce::AudioBuffer<float>> stems ((size_t) numStems);
    for (int s : wanted)
    {
        stems[(size_t) s].setSize (2, length);
        stems[(size_t) s].clear();
    }
    std::vector<float> weight ((size_t) total, 0.0f), input, output, stem[2];
    const size_t stemSize = session.outputSize / (size_t) numStems;
    const int lastStart = total - chunk;

    // Chunks from the end of the song on would only cover padding: skip them.
    const int songEnd = border + length;
    for (int start = 0; start <= lastStart && start < songEnd; start += step)
    {
        if (shouldCancel && shouldCancel())
            return {};

        const float* chunkAudio[] { padded[0].data() + start, padded[1].data() + start };
        spectrogram.forward (chunkAudio, input);
        if (! session.run (input, output, error))
            return {};

        // The part of this chunk that lies inside the song; summed straight into the output and
        // divided by the total fade weight at the end.
        const int from = std::max (0, border - start), to = std::min (chunk, border + length - start);
        for (int s = 0; s < numStems; ++s)
        {
            auto& buffer = stems[(size_t) s];
            if (buffer.getNumSamples() == 0 || from >= to)
                continue;
            spectrogram.inverse (output.data() + (size_t) s * stemSize, stem);
            for (int ch = 0; ch < 2; ++ch)
            {
                float* out = buffer.getWritePointer (ch, start - border);
                for (int i = from; i < to; ++i)
                    out[i] += stem[ch][(size_t) i] * fade[(size_t) i];
            }
        }
        for (int i = 0; i < chunk; ++i)
            weight[(size_t) (start + i)] += fade[(size_t) i];

        if (progress)
            progress ((float) std::min (start + step, songEnd) / (float) songEnd);
    }

    for (auto& buffer : stems)
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
        {
            float* out = buffer.getWritePointer (ch);
            for (int i = 0; i < length; ++i)
            {
                const float w = weight[(size_t) (border + i)];
                out[i] = w > 1e-6f ? out[i] / w : 0.0f;
            }
        }
    return stems;
}
#endif
} // namespace

//==============================================================================
bool DrumSeparator::isAvailable()
{
    return unavailableReason().isEmpty();
}

void DrumSeparator::Stopper::stop()
{
    const std::lock_guard<std::mutex> l (lock);
    flag = true;
   #if KITNAP_HAS_ONNX
    const auto* ort = static_cast<const OrtApi*> (api);
    for (auto* options : running)
        if (auto* status = ort->RunOptionsSetTerminate (static_cast<OrtRunOptions*> (options)))
            ort->ReleaseStatus (status);
   #endif
}

bool DrumSeparator::Stopper::begin (const void* ortApi, void* runOptions)
{
    const std::lock_guard<std::mutex> l (lock);
    if (flag)
        return false;
    api = ortApi;
    running.push_back (runOptions);
    return true;
}

void DrumSeparator::Stopper::end (void* runOptions)
{
    const std::lock_guard<std::mutex> l (lock);
    running.erase (std::remove (running.begin(), running.end(), runOptions), running.end());
}

juce::String DrumSeparator::backend()
{
    const juce::SpinLock::ScopedLockType lock (backendLock);
    return lastBackend;
}

juce::String DrumSeparator::unavailableReason()
{
   #if KITNAP_HAS_ONNX
    if (! findModel (drumsModel).existsAsFile())
        return "Separation model not found";
    if (! findModel (splitModel).existsAsFile())
        return "Drum split model not found";
    auto& runtime = Runtime::get();
    return runtime.api == nullptr ? runtime.error : juce::String();
   #else
    return "Built without AI separation";
   #endif
}

juce::AudioBuffer<float> DrumSeparator::toModelRate (const juce::AudioBuffer<float>& audio, double sampleRate)
{
    if (audio.getNumSamples() == 0 || audio.getNumChannels() == 0 || sampleRate <= 0.0)
        return {};
    return resample (audio, sampleRate, modelSampleRate, 2);
}

juce::AudioBuffer<float> DrumSeparator::separate (const juce::AudioBuffer<float>& source, double sampleRate,
                                                  const std::function<void (float)>& progress,
                                                  const std::function<bool()>& shouldCancel,
                                                  juce::String& error, Stopper* stopper)
{
   #if KITNAP_HAS_ONNX
    error = unavailableReason();
    if (error.isNotEmpty() || source.getNumSamples() == 0 || source.getNumChannels() == 0)
        return {};

    const auto mix = resample (source, sampleRate, modelSampleRate, 2);
    bool onGpu = false;
    auto attempt = [&] (bool allowGpu) -> juce::AudioBuffer<float>
    {
        auto& runtime = Runtime::get();
        Session session (runtime.api);
        session.stopper = stopper;
        if (! session.open (runtime.env, findModel (drumsModel), allowGpu, error))
            return {};
        onGpu = session.onGpu;
        // BS-RoFormer, drums only: [1, 2 channels, 1025 bins, frames, re/im] in and out.
        const auto& dims = session.inputDims;
        if (dims.size() != 5 || dims[1] != 2 || dims[2] != (1 << drumsModel.fftOrder) / 2 + 1 || dims[4] != 2
            || session.outputSize != session.inputSize)
        {
            error = "Unexpected separation model format";
            return {};
        }
        Spectrogram spectrogram (drumsModel.fftOrder, drumsModel.hop, (int) dims[2], (int) dims[3], true);

        // The model works on short chunks (its attention over time needs memory that grows with the
        // square of the chunk length); half a second of each chunk's edge is cross-faded with the next.
        auto stems = runChunked (session, spectrogram, 1, mix, (int) (0.5 * modelSampleRate), { 0 },
                                 progress, shouldCancel, error);
        return stems.empty() ? juce::AudioBuffer<float>() : std::move (stems[0]);
    };

    // If the GPU fails along the way, the CPU does it all again.
    auto drums = attempt (true);
    if (drums.getNumSamples() == 0 && onGpu && ! (shouldCancel && shouldCancel()) && ! (stopper && stopper->stopped()))
        drums = attempt (false);
    return drums;
   #else
    juce::ignoreUnused (source, sampleRate, progress, shouldCancel, stopper);
    error = unavailableReason();
    return {};
   #endif
}

namespace
{
// reduceBleed's work on one band, in frames of `order`-sized windows, bin by bin: where `part` is far
// quieter than `other` around there, it's turned down.
void turnDownBleed (juce::AudioBuffer<float>& part, const juce::AudioBuffer<float>& other, int order,
                    const std::function<bool()>& shouldCancel)
{
    using Complex = juce::dsp::Complex<float>;
    const int size = 1 << order, hop = size / 4, bins = size / 2 + 1, length = part.getNumSamples();

    // A periodic Hann window, for analysis and resynthesis: at a quarter-window hop, the squared
    // windows of the frames over any sample add up to 1.5.
    std::vector<float> window ((size_t) size);
    for (int i = 0; i < size; ++i)
        window[(size_t) i] = 0.5f - 0.5f * std::cos (juce::MathConstants<float>::twoPi * (float) i / (float) size);
    const float overlapGain = 1.5f;

    // The part is kept as it is while it is no more than 15 dB under the other; below that it is
    // turned down another 2 dB for every dB further under, so the other drum's faint copy, 30 to 60 dB
    // under that drum's own part, all but goes, while the part's own sound, even where the other
    // drum is louder at that moment, stays. The levels are compared over a third of an octave around
    // each bin: the copy can come out as narrow peaks, which on their own are much closer to the
    // other drum than the copy as a whole.
    const double keptDown = std::pow (10.0, -15.0 / 10.0);
    std::vector<int> lowestBin ((size_t) bins), highestBin ((size_t) bins);
    for (int b = 0; b < bins; ++b)
    {
        lowestBin[(size_t) b] = (int) std::floor (b * std::pow (2.0, -1.0 / 6.0));
        highestBin[(size_t) b] = std::min (bins - 1, (int) std::ceil (b * std::pow (2.0, 1.0 / 6.0)));
    }

    // Two channels go through one complex FFT, the left as its real part and the right as its
    // imaginary part: half the work of one real FFT each, and since a bin's gain is real and the
    // same for its mirror bin, the gains apply to both channels at once.
    juce::dsp::FFT fft (order);
    std::vector<Complex> frame ((size_t) size), scratch ((size_t) size);
    std::vector<std::vector<Complex>> spectra ((size_t) (part.getNumChannels() + 1) / 2, std::vector<Complex> ((size_t) size));
    std::vector<float> ownPower ((size_t) bins), otherPower ((size_t) bins), gains ((size_t) bins);
    std::vector<double> ownSum ((size_t) bins + 1), otherSum ((size_t) bins + 1);
    juce::AudioBuffer<float> out (part.getNumChannels(), length + size);
    out.clear();

    // Each channel pair's spectrum into `spectrum`, and both channels' power added to `power`: half
    // the bin's and its mirror bin's.
    auto analyse = [&] (const juce::AudioBuffer<float>& audio, int pair, int start, std::vector<Complex>& spectrum,
                        std::vector<float>& power)
    {
        const float* left = audio.getReadPointer (2 * pair);
        const float* right = 2 * pair + 1 < audio.getNumChannels() ? audio.getReadPointer (2 * pair + 1) : nullptr;
        std::fill (frame.begin(), frame.end(), Complex());
        for (int i = std::max (0, -start); i < size && start + i < audio.getNumSamples(); ++i)
            frame[(size_t) i] = { left[start + i] * window[(size_t) i], right != nullptr ? right[start + i] * window[(size_t) i] : 0.0f };
        fft.perform (frame.data(), spectrum.data(), false);
        for (int b = 0; b < bins; ++b)
            power[(size_t) b] += 0.5f * (std::norm (spectrum[(size_t) b]) + std::norm (spectrum[(size_t) ((size - b) % size)]));
    };

    // Frames start a window early, so every sample is covered by the same number of frames.
    for (int start = hop - size, n = 0; start < length; start += hop, ++n)
    {
        if (n % 256 == 0 && shouldCancel && shouldCancel())
            return;
        std::fill (ownPower.begin(), ownPower.end(), 0.0f);
        std::fill (otherPower.begin(), otherPower.end(), 0.0f);
        for (int pair = 0; pair < (int) spectra.size(); ++pair)
            analyse (part, pair, start, spectra[(size_t) pair], ownPower);
        for (int pair = 0; pair < (other.getNumChannels() + 1) / 2; ++pair)
            analyse (other, pair, start, scratch, otherPower);

        // Running sums over the bins, so each bin's third of an octave is a difference of two.
        for (int b = 0; b < bins; ++b)
        {
            ownSum[(size_t) b + 1] = ownSum[(size_t) b] + ownPower[(size_t) b];
            otherSum[(size_t) b + 1] = otherSum[(size_t) b] + otherPower[(size_t) b];
        }
        for (int b = 0; b < bins; ++b)
        {
            const auto from = (size_t) lowestBin[(size_t) b], to = (size_t) highestBin[(size_t) b] + 1;
            const double own = std::max (0.0, ownSum[to] - ownSum[from]);
            const double others = std::max (0.0, otherSum[to] - otherSum[from]) * keptDown;
            gains[(size_t) b] = own >= others ? 1.0f : (float) ((own / others) * (own / others));
        }

        for (int pair = 0; pair < (int) spectra.size(); ++pair)
        {
            const auto& spectrum = spectra[(size_t) pair];
            for (int i = 0; i < size; ++i)
                scratch[(size_t) i] = spectrum[(size_t) i] * gains[(size_t) std::min (i, size - i)];
            fft.perform (scratch.data(), frame.data(), true);
            float* left = out.getWritePointer (2 * pair);
            float* right = 2 * pair + 1 < out.getNumChannels() ? out.getWritePointer (2 * pair + 1) : nullptr;
            for (int i = std::max (0, -start); i < size; ++i)
            {
                const float w = window[(size_t) i] / overlapGain;
                left[start + i] += frame[(size_t) i].real() * w;
                if (right != nullptr)
                    right[start + i] += frame[(size_t) i].imag() * w;
            }
        }
    }
    for (int ch = 0; ch < part.getNumChannels(); ++ch)
        part.copyFrom (ch, 0, out, ch, 0, length);
}

// The lows of a buffer, with no phase shift: a Butterworth low-pass run forwards, then backwards.
void lowsOf (juce::AudioBuffer<float>& audio, double cutoff)
{
    const auto coefficients = juce::IIRCoefficients::makeLowPass (DrumSeparator::modelSampleRate, cutoff);
    const int n = audio.getNumSamples();
    for (int ch = 0; ch < audio.getNumChannels(); ++ch)
    {
        float* x = audio.getWritePointer (ch);
        for (int pass = 0; pass < 2; ++pass)
        {
            juce::IIRFilter filter;
            filter.setCoefficients (coefficients);
            filter.processSamples (x, n);
            std::reverse (x, x + n);
        }
    }
}
} // namespace

void DrumSeparator::reduceBleed (std::vector<juce::AudioBuffer<float>>& parts, DrumPart part, DrumPart from,
                                 const std::function<bool()>& shouldCancel)
{
    const auto p = (size_t) part, f = (size_t) from;
    if (p == f || std::max (p, f) >= parts.size() || parts[p].getNumSamples() == 0 || parts[f].getNumSamples() == 0)
        return;
    auto& target = parts[p];
    const auto& source = parts[f];

    // Two bands, each looked at in its own detail. Below lowsCutoff, where a kick's ringing and a
    // snare's body sit only a few tens of Hz apart, in 46 ms windows (21 Hz apart); above it, where
    // a snare's crack must be caught right as it starts, in 12 ms windows (86 Hz apart). The bands
    // add up to the part exactly.
    constexpr double lowsCutoff = 1000.0;
    juce::AudioBuffer<float> targetLows, sourceLows, sourceHighs;
    targetLows.makeCopyOf (target);
    lowsOf (targetLows, lowsCutoff);
    sourceLows.makeCopyOf (source);
    lowsOf (sourceLows, lowsCutoff);
    sourceHighs.makeCopyOf (source);
    for (int ch = 0; ch < target.getNumChannels(); ++ch)
        target.addFrom (ch, 0, targetLows, ch, 0, target.getNumSamples(), -1.0f);
    for (int ch = 0; ch < source.getNumChannels(); ++ch)
        sourceHighs.addFrom (ch, 0, sourceLows, ch, 0, source.getNumSamples(), -1.0f);

    // The two bands at the same time, as they share nothing.
    std::thread lowsThread ([&] { turnDownBleed (targetLows, sourceLows, 11, shouldCancel); });
    turnDownBleed (target, sourceHighs, 9, shouldCancel);
    lowsThread.join();
    for (int ch = 0; ch < target.getNumChannels(); ++ch)
        target.addFrom (ch, 0, targetLows, ch, 0, target.getNumSamples());
}

std::vector<juce::AudioBuffer<float>> DrumSeparator::split (const juce::AudioBuffer<float>& drums,
                                                            const std::vector<DrumPart>& wanted,
                                                            const std::function<void (float)>& progress,
                                                            const std::function<bool()>& shouldCancel,
                                                            juce::String& error, Stopper* stopper)
{
   #if KITNAP_HAS_ONNX
    error = unavailableReason();
    if (error.isNotEmpty() || drums.getNumSamples() == 0 || drums.getNumChannels() == 0)
        return {};

    std::vector<int> parts;
    for (auto part : wanted)
        parts.push_back ((int) part);
    bool onGpu = false;
    auto attempt = [&] (bool allowGpu) -> std::vector<juce::AudioBuffer<float>>
    {
        auto& runtime = Runtime::get();
        Session session (runtime.api);
        session.stopper = stopper;
        if (! session.open (runtime.env, findModel (splitModel), allowGpu, error))
            return {};
        onGpu = session.onGpu;
        // MDX23C: [1, 4, bins, frames] in, [1, parts, 4, bins, frames] out.
        const auto& dims = session.inputDims;
        if (dims.size() != 4 || dims[1] != 4 || dims[2] > (1 << splitModel.fftOrder) / 2 + 1
            || session.outputSize != session.inputSize * (size_t) numDrumParts)
        {
            error = "Unexpected drum split model format";
            return {};
        }
        Spectrogram spectrogram (splitModel.fftOrder, splitModel.hop, (int) dims[2], (int) dims[3]);
        // Chunks overlap by half: every sample is covered twice.
        return runChunked (session, spectrogram, numDrumParts, drums, spectrogram.chunkLength() / 2, parts,
                           progress, shouldCancel, error);
    };

    // If the GPU fails along the way, the CPU does it all again.
    auto result = attempt (true);
    if (result.empty() && onGpu && ! (shouldCancel && shouldCancel()) && ! (stopper && stopper->stopped()))
        result = attempt (false);
    return result;
   #else
    juce::ignoreUnused (drums, wanted, progress, shouldCancel, stopper);
    error = "Built without AI separation";
    return {};
   #endif
}
} // namespace kitnap
