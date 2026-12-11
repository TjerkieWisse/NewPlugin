#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_core/juce_core.h>
#include <atomic>
#include <functional>
#include <mutex>
#include <vector>

namespace kitnap
{
// The two AI models KITNAP runs: ZFTurbo's 4-stem BS-RoFormer pulls the drum stem out of a full mix,
// then KITNAP's own drum split model splits that stem into kick, snare, toms, hi-hat and cymbals.
//
// ONNX Runtime and the models are looked up next to the plugin binary (in "Resources" or
// "../Resources", which is Contents/Resources inside a plugin bundle), then in the shared
// "KITNAP" folder the installer fills (C:\ProgramData, /Library/Application Support, ~/.config).
// Both models are needed: when the runtime or either model is missing, isAvailable() is false and
// KITNAP can't make a kit.
class DrumSeparator
{
public:
    static constexpr double modelSampleRate = 44100.0;

    static bool isAvailable();

    // Why isAvailable() is false, for showing to the user.
    static juce::String unavailableReason();

    // Where the last model run happened: "Core ML (GPU)" on a Mac, otherwise "CPU".
    static juce::String backend();

    // Lets another thread stop separate() or split() within moments, even in the middle of a model
    // run (shouldCancel is only asked between chunks, and one chunk can take many seconds). A thread
    // running a model must never be killed: that leaves ONNX Runtime broken.
    class Stopper
    {
    public:
        void stop();
        bool stopped() const noexcept { return flag.load(); }

        // For the model runs: registers a run (its OrtRunOptions) that stop() ends. False when
        // already stopped.
        bool begin (const void* ortApi, void* runOptions);
        void end (void* runOptions);

    private:
        std::atomic<bool> flag { false };
        std::mutex lock;
        std::vector<void*> running;
        const void* api = nullptr;
    };

    // The audio at modelSampleRate (stereo), resampled the same way separate() does: sample-aligned
    // with its output.
    static juce::AudioBuffer<float> toModelRate (const juce::AudioBuffer<float>& audio, double sampleRate);

    // Returns the drum stem at modelSampleRate (stereo), or an empty buffer on failure or cancel.
    // progress receives 0..1. Runs on the calling thread and takes a few minutes for a full song.
    static juce::AudioBuffer<float> separate (const juce::AudioBuffer<float>& source, double sampleRate,
                                              const std::function<void (float)>& progress,
                                              const std::function<bool()>& shouldCancel,
                                              juce::String& error, Stopper* stopper = nullptr);

    // The second model splits the drum stem into its parts, in this order.
    enum class DrumPart { kick, snare, toms, hihat, cymbals };
    static constexpr int numDrumParts = 5;

    // Splits a drum stem (stereo, at modelSampleRate) into its parts. Returns numDrumParts buffers,
    // indexed by DrumPart, where only the wanted ones are filled; an empty vector on failure or cancel.
    // Takes about as long as the song itself on a laptop.
    static std::vector<juce::AudioBuffer<float>> split (const juce::AudioBuffer<float>& drums,
                                                        const std::vector<DrumPart>& wanted,
                                                        const std::function<void (float)>& progress,
                                                        const std::function<bool()>& shouldCancel,
                                                        juce::String& error, Stopper* stopper = nullptr);

    // The split leaves a faint copy of every drum in the other parts: the snare's crack can be heard
    // in the kick part, say. This takes `from`'s copy out of `part` (both indexed by DrumPart): in
    // every small slice of the sound (46 ms and 21 Hz below 1 kHz, 12 ms and 86 Hz above) where `part`
    // is more than 15 dB under `from` over a third of an octave around it, `part` is turned down. It
    // looks at `from` only: against the hi-hat part too, a kick on the same beat as a hat would lose
    // some of its click. When `shouldCancel` says so, it stops within moments, leaving `part` half done.
    static void reduceBleed (std::vector<juce::AudioBuffer<float>>& parts, DrumPart part, DrumPart from,
                             const std::function<bool()>& shouldCancel = {});
};
} // namespace kitnap
