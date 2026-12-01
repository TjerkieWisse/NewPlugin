#include "DrumAnalyzer.h"
#include <juce_dsp/juce_dsp.h>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>

namespace kitnap
{
namespace
{
constexpr float pi = juce::MathConstants<float>::pi;

// The longest a pad's sound may be: long enough for a crash to ring out.
double maxSecondsFor (SplitPart p)
{
    switch (p)
    {
        case SplitPart::kick:    return 1.5;
        case SplitPart::snare:   return 1.5;
        case SplitPart::toms:    return 2.0;
        case SplitPart::hihat:   return 1.5;
        case SplitPart::cymbals: return 4.0;
    }
    return 1.5;
}

std::vector<float> toMono (const juce::AudioBuffer<float>& audio)
{
    const int n = audio.getNumSamples(), channels = audio.getNumChannels();
    std::vector<float> mono ((size_t) n, 0.0f);
    for (int ch = 0; ch < channels; ++ch)
        juce::FloatVectorOperations::addWithMultiply (mono.data(), audio.getReadPointer (ch), 1.0f / (float) channels, n);
    return mono;
}

std::vector<float> hannWindow (int size)
{
    std::vector<float> w ((size_t) size);
    for (int i = 0; i < size; ++i)
        w[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * pi * (float) i / (float) size);
    return w;
}

//==============================================================================
// Spectral flux on log-compressed magnitudes: how much new energy appears in each frame.
// Returns approximate onset positions (samples).
std::vector<int> detectOnsets (const std::vector<float>& signal, double sr)
{
    constexpr int order = 10, size = 1 << order, hop = size / 4, bins = size / 2;
    // Silence in front, so a hit right at the start is seen arriving too.
    std::vector<float> x ((size_t) size, 0.0f);
    x.insert (x.end(), signal.begin(), signal.end());
    const int n = (int) x.size();
    if (n < size * 2)
        return {};
    const int frames = (n - size) / hop + 1;
    juce::dsp::FFT fft (order);
    const auto window = hannWindow (size);
    std::vector<float> buffer ((size_t) size * 2);

    auto magnitudes = [&] (int frame, std::vector<float>& out)
    {
        std::fill (buffer.begin(), buffer.end(), 0.0f);
        for (int i = 0; i < size; ++i)
            buffer[(size_t) i] = x[(size_t) (frame * hop + i)] * window[(size_t) i];
        fft.performFrequencyOnlyForwardTransform (buffer.data(), true);
        out.assign (buffer.begin(), buffer.begin() + bins + 1);
    };

    // The compression is relative to the loudest bin anywhere in the part, so it doesn't matter how
    // loud the part is.
    std::vector<float> mag;
    float reference = 0.0f;
    for (int f = 0; f < frames; ++f)
    {
        magnitudes (f, mag);
        reference = std::max (reference, *std::max_element (mag.begin(), mag.end()));
    }
    if (reference <= 0.0f)
        return {};
    const float scale = 1000.0f / reference;

    std::vector<float> flux ((size_t) frames, 0.0f), previous ((size_t) bins + 1, 0.0f), current ((size_t) bins + 1);
    for (int f = 0; f < frames; ++f)
    {
        magnitudes (f, mag);
        for (int b = 1; b <= bins; ++b)
            current[(size_t) b] = std::log1p (mag[(size_t) b] * scale);
        if (f > 0)
            for (int b = 1; b <= bins; ++b)
                flux[(size_t) f] += std::max (0.0f, current[(size_t) b] - previous[(size_t) b]);
        std::swap (previous, current);
    }

    // Peaks that stand out from their surroundings (+-90 ms) and from the part as a whole.
    const float maxFlux = *std::max_element (flux.begin(), flux.end());
    const int localRadius = 3, averageRadius = std::max (1, (int) (0.09 * sr / hop));
    std::vector<int> onsets;
    for (int f = 1; f < frames; ++f)
    {
        bool isPeak = true;
        for (int k = std::max (0, f - localRadius); k <= std::min (frames - 1, f + localRadius) && isPeak; ++k)
            isPeak = flux[(size_t) k] <= flux[(size_t) f];
        if (! isPeak)
            continue;
        double sum = 0.0;
        int count = 0;
        for (int k = std::max (0, f - averageRadius); k <= std::min (frames - 1, f + averageRadius); ++k, ++count)
            sum += flux[(size_t) k];
        if (flux[(size_t) f] > 1.5f * (float) (sum / count) + 0.05f * maxFlux)
            onsets.push_back (f * hop + size / 2 - size);
    }
    return onsets;
}

// Where exactly the hit starts: the point where the power of the next 3 ms rises most above that of the
// 12 ms before (so a previous hit still ringing doesn't count), searched around the frame-based
// estimate. energy holds a running sum of squares.
int refineOnset (const std::vector<double>& energy, int approx, double sr)
{
    const int n = (int) energy.size() - 1;
    const int after = (int) (0.003 * sr), before = (int) (0.012 * sr), step = 8, reach = 768;
    auto power = [&] (int from, int to)
    {
        from = juce::jlimit (0, n, from);
        to = juce::jlimit (0, n, to);
        return to > from ? (energy[(size_t) to] - energy[(size_t) from]) / (to - from) : 0.0;
    };
    const double floor = 1e-12;
    int best = juce::jlimit (0, n, approx);
    double bestRatio = 0.0;
    for (int t = std::max (0, approx - reach); t <= std::min (n - 1, approx + reach); t += step)
        if (const double ratio = (power (t, t + after) + floor) / (power (t - before, t) + floor); ratio > bestRatio)
        {
            bestRatio = ratio;
            best = t;
        }
    return best;
}

//==============================================================================
// What a hit sounds like: band levels (dB) in its first 80 ms, 24 bands from 40 Hz to 16 kHz in four
// 20 ms slices, with the overall level taken out so a quieter hit of the same drum still matches.
class Fingerprinter
{
public:
    static constexpr int numBands = 24, numSlices = 4;
    static constexpr float floorDb = 40.0f;
    using Print = std::vector<float>; // numBands per slice, as many slices as the hit has room for

    explicit Fingerprinter (double sampleRate)
        : sr (sampleRate), sliceLength ((int) (0.02 * sampleRate)), fft (order), window (hannWindow (sliceLength))
    {
        const double binHz = sr / size;
        bandOfBin.assign ((size_t) size / 2 + 1, -1);
        for (int b = 1; b <= size / 2; ++b)
        {
            const double hz = b * binHz;
            if (hz >= 40.0 && hz < 16000.0)
                bandOfBin[(size_t) b] = juce::jlimit (0, numBands - 1, (int) (numBands * std::log (hz / 40.0) / std::log (16000.0 / 40.0)));
        }
        buffer.resize ((size_t) size * 2);
    }

    Print make (const std::vector<float>& x, int onset, int available)
    {
        // What is still sounding from before the hit (the previous hit ringing on) is taken out of
        // every slice, so only what the hit itself adds is compared.
        const auto before = bandEnergies (x, onset - sliceLength);
        const int slices = juce::jlimit (1, numSlices, available / sliceLength);
        Print print ((size_t) (slices * numBands), 0.0f);
        for (int s = 0; s < slices; ++s)
        {
            const auto energy = bandEnergies (x, onset + s * sliceLength);
            for (int band = 0; band < numBands; ++band)
                print[(size_t) (s * numBands + band)] = (float) (10.0 * std::log10 (std::max (0.0, energy[(size_t) band] - before[(size_t) band]) + 1e-20));
        }
        // Relative to the loudest band, so the level doesn't matter. Bands more than 40 dB below it
        // don't shape the sound (and are mostly other drums' bleed): they all count as -40 dB.
        const float top = *std::max_element (print.begin(), print.end());
        for (auto& v : print)
            v = std::max (v - top, -floorDb);
        return print;
    }

    std::array<double, numBands> bandEnergies (const std::vector<float>& x, int start)
    {
        std::fill (buffer.begin(), buffer.end(), 0.0f);
        for (int i = 0; i < sliceLength; ++i)
            if (const int idx = start + i; idx >= 0 && idx < (int) x.size())
                buffer[(size_t) i] = x[(size_t) idx] * window[(size_t) i];
        fft.performFrequencyOnlyForwardTransform (buffer.data(), true);
        std::array<double, numBands> energy {};
        for (int b = 1; b <= size / 2; ++b)
            if (const int band = bandOfBin[(size_t) b]; band >= 0)
                energy[(size_t) band] += (double) buffer[(size_t) b] * buffer[(size_t) b];
        return energy;
    }

    // RMS difference in dB over the bands that are audible in either hit, in the slices both have.
    static float distance (const Print& a, const Print& b)
    {
        const size_t n = std::min (a.size(), b.size());
        double sum = 0.0;
        int count = 0;
        for (size_t i = 0; i < n; ++i)
            if (a[i] > -floorDb || b[i] > -floorDb)
            {
                const double d = a[i] - b[i];
                sum += d * d;
                ++count;
            }
        return count > 0 ? (float) std::sqrt (sum / count) : 0.0f;
    }

private:
    static constexpr int order = 11, size = 1 << order;
    double sr;
    int sliceLength;
    juce::dsp::FFT fft;
    std::vector<float> window, buffer;
    std::vector<int> bandOfBin;
};

//==============================================================================
// Groups of hits that differ on average by less than sameSoundFactor times the part's typical
// distance between a hit and its closest match (kept between minSameSound and maxSameSound dB) are
// the same sound.
constexpr float minSameSound = 2.0f, maxSameSound = 12.0f, sameSoundFactor = 3.0f;

struct Hit
{
    int onset = 0;      // where the hit starts
    int end = 0;        // where its sound ends: the next hit, the pad's maximum length, or silence
    float peak = 0.0f;  // loudest sample in its first 50 ms
    float before = 0.0f; // level just before it (the previous hit's tail), relative to its own level
    Fingerprinter::Print print;
};

float rms (const std::vector<float>& x, int from, int to)
{
    from = std::max (0, from);
    to = std::min ((int) x.size(), to);
    if (to <= from)
        return 0.0f;
    double sum = 0.0;
    for (int i = from; i < to; ++i)
        sum += (double) x[(size_t) i] * x[(size_t) i];
    return (float) std::sqrt (sum / (to - from));
}

// How a hit dies away: its level in 20 ms steps over its first 300 ms (or up to where its sound ends),
// in dB relative to its first 20 ms, no lower than -60 dB.
std::vector<float> decayOf (const std::vector<float>& x, int onset, int end, double sr)
{
    const int step = std::max (1, (int) (0.02 * sr));
    const float first = rms (x, onset, onset + step) + 1e-9f;
    std::vector<float> levels;
    for (int i = onset; i + step <= std::min (end, onset + (int) (0.3 * sr)); i += step)
        levels.push_back (std::max (-60.0f, juce::Decibels::gainToDecibels (rms (x, i, i + step) / first, -60.0f)));
    return levels;
}

template <typename T>
T median (std::vector<T> v)
{
    std::nth_element (v.begin(), v.begin() + (std::ptrdiff_t) (v.size() / 2), v.end());
    return v[v.size() / 2];
}

// Where a cut-out sound should end, from where its sound ends (`end`): a few ms earlier when, in its
// last 50 ms, it has died away (30 dB under its peak) and then swells up again. That's what comes next
// in the part leaking in (the models smear every hit back in time by up to their 46 ms window, so a
// hit's lead-in comes before its onset): the sound then ends where it was quietest, before the swell.
int endBeforeSwell (const std::vector<float>& x, int onset, int end, float peak, double sr)
{
    const int step = std::max (1, (int) (0.005 * sr));
    const int from = std::max (onset + (int) (0.05 * sr), end - (int) (0.05 * sr));
    std::vector<float> levels;
    for (int i = from; i + step <= end; i += step)
        levels.push_back (rms (x, i, i + step));
    if (levels.size() < 2)
        return end;
    const auto quietest = std::min_element (levels.begin(), levels.end());
    if (*quietest > peak * juce::Decibels::decibelsToGain (-30.0f))
        return end;
    const bool swells = std::any_of (quietest + 1, levels.end(),
                                     [q = *quietest] (float l) { return l > q * juce::Decibels::decibelsToGain (6.0f); });
    return swells ? from + (int) (quietest - levels.begin() + 1) * step : end;
}

// Finds the hits in one part, with where each one's sound ends.
// Only hits inside `regions` count (all of x when empty), from 30 ms after a region's start on (its
// first moments may be the middle of a sound), and a sound ends at its region's end at the latest.
std::vector<Hit> findHits (const std::vector<float>& x, double sr, SplitPart splitPart, float loudestPart,
                           std::vector<juce::Range<int>> regions)
{
    const int n = (int) x.size();
    const bool wholePart = regions.empty();
    if (wholePart)
        regions.push_back ({ 0, n });
    auto regionOf = [&] (int position) -> const juce::Range<int>*
    {
        for (auto& r : regions)
            if (r.contains (position))
                return &r;
        return nullptr;
    };
    const int settle = (int) (0.03 * sr);
    // Of the first difference, which favours the attack's high end over low notes still ringing.
    std::vector<double> energy ((size_t) n + 1, 0.0);
    for (int i = 0; i < n; ++i)
    {
        const double d = x[(size_t) i] - (i > 0 ? x[(size_t) i - 1] : 0.0f);
        energy[(size_t) i + 1] = energy[(size_t) i] + d * d;
    }

    std::vector<int> refined, onsets;
    for (int approx : detectOnsets (x, sr))
        refined.push_back (refineOnset (energy, approx, sr));
    std::sort (refined.begin(), refined.end());
    for (int onset : refined)
        // Two estimates of the same hit (25 ms apart at most): keep the first.
        if (onsets.empty() || onset - onsets.back() >= (int) (0.025 * sr))
            onsets.push_back (onset);

    std::vector<Hit> hits;
    for (int onset : onsets)
    {
        const auto* region = regionOf (onset);
        if (region == nullptr || (! wholePart && onset < region->getStart() + settle))
            continue;
        Hit h;
        h.onset = onset;
        for (int i = onset; i < std::min (n, onset + (int) (0.05 * sr)); ++i)
            h.peak = std::max (h.peak, std::abs (x[(size_t) i]));
        hits.push_back (std::move (h));
    }
    if (hits.empty())
        return hits;

    // What the split leaves of other drums in this part is far quieter than the part's own hits:
    // keep hits within 30 dB of the part's typical loud one. A part that only holds such leftovers
    // (a song without toms, say) is far below the drums as a whole: nothing more than 35 dB under
    // the loudest part counts.
    std::vector<float> peaks;
    for (auto& h : hits)
        peaks.push_back (h.peak);
    std::sort (peaks.begin(), peaks.end());
    const float typical = peaks[(size_t) ((peaks.size() - 1) * 9 / 10)];
    const float gate = std::max ({ typical * juce::Decibels::decibelsToGain (-30.0f), loudestPart * juce::Decibels::decibelsToGain (-35.0f),
                                   juce::Decibels::decibelsToGain (-80.0f) });
    hits.erase (std::remove_if (hits.begin(), hits.end(), [gate] (auto& h) { return h.peak < gate; }), hits.end());

    const int preroll = (int) (0.002 * sr);
    const int maxLength = (int) (maxSecondsFor (splitPart) * sr);
    const int window = std::max (1, (int) (0.01 * sr));
    for (auto& h : hits)
    {
        // The part's next hit, counting the ones too quiet to keep.
        const auto following = std::upper_bound (onsets.begin(), onsets.end(), h.onset);
        const int next = following != onsets.end() ? *following - preroll : n;
        h.end = std::min ({ next, h.onset + maxLength, regionOf (h.onset)->getEnd() });

        // Where it has died away, if that comes sooner: 45 dB below its loudest 10 ms, and staying
        // there for 100 ms (so the sample doesn't carry on with faint bleed from other drums). And
        // where something new starts in the part (the level jumps 10 dB from where it had got down
        // to), even when that was too quiet to count as a hit.
        std::vector<float> levels;
        for (int i = h.onset; i + window <= h.end; i += window)
            levels.push_back (rms (x, i, i + window));
        if (! levels.empty())
        {
            // Its own loudest moment, in its first 50 ms (later on, it may be the next hit's).
            const auto loudest = std::max_element (levels.begin(), levels.begin() + std::min<std::ptrdiff_t> ((std::ptrdiff_t) levels.size(), 5));
            const float quiet = *loudest * juce::Decibels::decibelsToGain (-45.0f);
            const auto hold = (std::ptrdiff_t) std::max (1, (int) (0.1 * sr) / window);
            auto lowest = loudest;
            for (auto it = loudest; it != levels.end(); ++it)
            {
                if (*it > *lowest * juce::Decibels::decibelsToGain (10.0f) && *it > quiet)
                {
                    h.end = std::min (h.end, h.onset + (int) (lowest - levels.begin() + 1) * window);
                    break;
                }
                if (*it < *lowest)
                    lowest = it;
                if (std::all_of (it, std::min (levels.end(), it + hold), [quiet] (float l) { return l < quiet; }))
                {
                    h.end = std::min (h.end, h.onset + (int) (it - levels.begin() + 1) * window);
                    break;
                }
            }
        }

        h.before = h.peak > 0.0f ? rms (x, h.onset - (int) (0.02 * sr), h.onset - preroll) / h.peak : 0.0f;
    }
    return hits;
}

// Groups the hits that sound alike, by average-linkage clustering: every hit starts as its own
// group, and the two groups whose hits are closest on average are merged, again and again, until
// the closest two are further apart than the threshold. Unlike grouping around one leading hit,
// a group can't swallow a different sound just because one hit sits between the two (in a song
// whose beat changes, each beat's kick stays its own sound). How much hits of the same drum differ
// depends on the song (a programmed sample barely changes, a live drummer does, and other drums
// bleed into every part), so the threshold follows the part: a few times the typical distance
// between a hit and its closest match.
std::vector<std::vector<size_t>> groupHits (const std::vector<Hit>& hits)
{
    const size_t n = hits.size();
    if (n < 2)
        return n == 1 ? std::vector<std::vector<size_t>> { { 0 } } : std::vector<std::vector<size_t>> {};

    std::vector<float> distances (n * n, 0.0f), closest (n, std::numeric_limits<float>::max());
    for (size_t i = 0; i < n; ++i)
        for (size_t j = i + 1; j < n; ++j)
        {
            const float d = Fingerprinter::distance (hits[i].print, hits[j].print);
            distances[i * n + j] = distances[j * n + i] = d;
            closest[i] = std::min (closest[i], d);
            closest[j] = std::min (closest[j], d);
        }
    auto typical = closest;
    std::nth_element (typical.begin(), typical.begin() + (long) n / 2, typical.end());
    const float threshold = juce::jlimit (minSameSound, maxSameSound, sameSoundFactor * typical[n / 2]);

    // `between` holds the average distance between groups (updated as they merge); each group
    // remembers its closest other group, so finding the next merge is a single scan.
    auto between = distances;
    std::vector<std::vector<size_t>> members (n);
    std::vector<bool> alive (n, true);
    std::vector<size_t> nearest (n, 0);
    std::vector<float> nearestDistance (n);
    auto findNearest = [&] (size_t i)
    {
        nearestDistance[i] = std::numeric_limits<float>::max();
        for (size_t k = 0; k < n; ++k)
            if (k != i && alive[k] && between[i * n + k] < nearestDistance[i])
            {
                nearestDistance[i] = between[i * n + k];
                nearest[i] = k;
            }
    };
    for (size_t i = 0; i < n; ++i)
    {
        members[i] = { i };
        findNearest (i);
    }

    for (;;)
    {
        size_t a = n;
        for (size_t i = 0; i < n; ++i)
            if (alive[i] && (a == n || nearestDistance[i] < nearestDistance[a]))
                a = i;
        if (a == n || nearestDistance[a] > threshold)
            break;

        // Merge b into a; the distance from the merged group to any other is the size-weighted
        // average of the two.
        const size_t b = nearest[a];
        const auto sizeA = (float) members[a].size(), sizeB = (float) members[b].size();
        for (size_t k = 0; k < n; ++k)
            if (alive[k] && k != a && k != b)
                between[a * n + k] = between[k * n + a] = (sizeA * between[a * n + k] + sizeB * between[b * n + k]) / (sizeA + sizeB);
        members[a].insert (members[a].end(), members[b].begin(), members[b].end());
        members[b].clear();
        alive[b] = false;

        findNearest (a);
        for (size_t k = 0; k < n; ++k)
            if (alive[k] && k != a)
            {
                if (nearest[k] == a || nearest[k] == b)
                    findNearest (k);
                else if (between[k * n + a] < nearestDistance[k])
                {
                    nearestDistance[k] = between[k * n + a];
                    nearest[k] = a;
                }
            }
    }

    std::vector<std::vector<size_t>> groups;
    for (size_t i = 0; i < n; ++i)
        if (alive[i])
            groups.push_back (std::move (members[i]));
    return groups;
}
} // namespace

//==============================================================================
AnalysisResult DrumAnalyzer::extract (const std::vector<juce::AudioBuffer<float>>& parts, double sr,
                                      const std::function<void (float)>& progress,
                                      const std::function<bool()>& shouldCancel,
                                      const std::vector<juce::Range<int>>& regions,
                                      Sources sources)
{
    AnalysisResult result;
    if ((int) parts.size() != numSplitParts || sr <= 0.0)
        return result;

    // The earlier stages only count when they line up with the parts.
    const int partLength = parts.front().getNumSamples();
    auto fits = [partLength] (const juce::AudioBuffer<float>* b)
    {
        return b != nullptr && b->getNumSamples() == partLength && b->getNumChannels() > 0;
    };
    if (! fits (sources.drums))
        sources = {};
    if (! fits (sources.song))
        sources.song = nullptr;

    // Power in [start, start + length), all channels.
    auto energy = [] (const juce::AudioBuffer<float>& b, int start, int length)
    {
        double sum = 0.0;
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
        {
            const float* s = b.getReadPointer (ch, start);
            for (int i = 0; i < length; ++i)
                sum += (double) s[i] * s[i];
        }
        return sum;
    };
    const double cleanRatio = std::pow (10.0, cleanBelowDb / 10.0);

    // Every part's hits first, the toms' too: a sound only counts as clean when no other part has a
    // hit sounding with it.
    float loudestPart = 0.0f;
    for (auto& part : parts)
        for (int ch = 0; ch < part.getNumChannels(); ++ch)
            loudestPart = std::max (loudestPart, part.getMagnitude (ch, 0, part.getNumSamples()));
    std::vector<std::vector<float>> monos ((size_t) numSplitParts);
    std::vector<std::vector<Hit>> partHits ((size_t) numSplitParts);
    for (int c = 0; c < numSplitParts; ++c)
    {
        if (shouldCancel && shouldCancel())
            return {};
        const auto& part = parts[(size_t) c];
        if (part.getNumSamples() == 0 || part.getNumChannels() == 0)
            continue;
        monos[(size_t) c] = toMono (part);
        partHits[(size_t) c] = findHits (monos[(size_t) c], sr, (SplitPart) c, loudestPart, regions);
    }

    // How much of part c's sound from `start` on has nothing else with it: up to where another
    // part's next hit comes in (a hat over a kick is far quieter than the kick, but it's all you hear
    // in the highs), and 0 when one is still sounding at the start, or when the other parts hold
    // more than a trace there anyway.
    auto cleanLength = [&] (int c, int start, int length)
    {
        if (sources.drums == nullptr || length <= 0 || start < 0 || start + length > partLength)
            return 0;
        int clean = length;
        for (int o = 0; o < numSplitParts; ++o)
            if (o != c)
                for (auto& h : partHits[(size_t) o])
                    if (h.onset < start + clean && h.end > start)
                        clean = std::max (0, h.onset - start);
        if (clean == 0)
            return 0;
        const double own = energy (parts[(size_t) c], start, clean);
        double others = 0.0;
        for (int o = 0; o < numSplitParts; ++o)
            if (o != c)
                others += energy (parts[(size_t) o], start, clean);
        return own > 0.0 && others < own * 0.01 ? clean : 0; // the rest 20 dB under it
    };
    // The attack is where the split loses the highs; a clean stretch shorter than this isn't used.
    // From the drum stem only the attack is taken: its tail carries more of the song's music than the
    // part does. The song itself (where it's only drums) is used for the whole clean stretch.
    const int minClean = (int) (0.03 * sr), stemAttack = (int) (0.06 * sr);
    // Whether the song holds nothing but the drums in this window: what isn't drums is
    // cleanBelowDb under them.
    auto onlyDrumsIn = [&] (int start, int length)
    {
        if (sources.song == nullptr)
            return false;
        const auto& song = *sources.song;
        const auto& drums = *sources.drums;
        double rest = 0.0;
        for (int ch = 0; ch < song.getNumChannels(); ++ch)
        {
            const float* s = song.getReadPointer (ch, start);
            const float* d = drums.getReadPointer (std::min (ch, drums.getNumChannels() - 1), start);
            for (int i = 0; i < length; ++i)
                rest += (double) (s[i] - d[i]) * (s[i] - d[i]);
        }
        return rest < energy (drums, start, length) * cleanRatio;
    };

    const int preroll = (int) (0.002 * sr), fadeOut = (int) (0.005 * sr);
    Fingerprinter fingerprinter (sr);

    for (int c = 0; c < numSplitParts; ++c)
    {
        if (shouldCancel && shouldCancel())
            return {};

        const auto splitPart = (SplitPart) c;
        const auto& part = parts[(size_t) c];
        if (padForPart (splitPart) < 0 || part.getNumSamples() == 0 || part.getNumChannels() == 0)
            continue;
        const auto drumClass = (DrumClass) padForPart (splitPart);
        const auto& x = monos[(size_t) c];
        auto hits = partHits[(size_t) c];
        for (auto& h : hits)
            h.print = fingerprinter.make (x, h.onset, h.end - h.onset);

        // The hits of this part on the waveform.
        const auto firstIndex = (int) result.hits.size();
        for (auto& h : hits)
            result.hits.push_back ({ h.onset, drumClass, h.peak });

        auto groups = groupHits (hits);

        // A sound that occurs only once (or in under 2% of the part's hits) is usually a leftover of
        // something else; keep it only if nothing in the part repeats. Most frequent first.
        std::stable_sort (groups.begin(), groups.end(), [] (auto& a, auto& b) { return a.size() > b.size(); });
        const size_t minHits = std::max<size_t> (2, (hits.size() + 49) / 50);
        if (! groups.empty() && groups.front().size() >= minHits)
            groups.erase (std::remove_if (groups.begin(), groups.end(), [minHits] (auto& g) { return g.size() < minHits; }), groups.end());
        else if (groups.size() > 1)
            groups.resize (1);
        if (groups.size() > (size_t) maxVariationsPerPart)
            groups.resize ((size_t) maxVariationsPerPart);

        for (auto& group : groups)
        {
            // The cleanest hit: among the loud ones (within 6 dB of the loudest), the one with the most
            // room to ring out and the least of the previous hit's tail underneath it, unless it dies away
            // unlike the group's hits typically do (a roll or flam, where quick repeats keep it loud,
            // looks like a hit with plenty of room).
            float loudest = 0.0f;
            for (size_t k : group)
                loudest = std::max (loudest, hits[k].peak);
            std::vector<size_t> loud;
            for (size_t k : group)
                if (hits[k].peak >= loudest * 0.5f)
                    loud.push_back (k);
            int longest = 1;
            std::vector<std::vector<float>> decays;
            size_t steps = 0;
            for (size_t k : loud)
            {
                longest = std::max (longest, hits[k].end - hits[k].onset);
                decays.push_back (decayOf (x, hits[k].onset, hits[k].end, sr));
                steps = std::max (steps, decays.back().size());
            }
            std::vector<float> typicalDecay;
            for (size_t step = 0; step < steps; ++step)
            {
                std::vector<float> levels;
                for (auto& d : decays)
                    if (step < d.size())
                        levels.push_back (d[step]);
                typicalDecay.push_back (median (levels));
            }

            size_t best = loud.front();
            float bestScore = -1e9f;
            for (size_t i = 0; i < loud.size(); ++i)
            {
                const auto& h = hits[loud[i]];
                const float room = (float) (h.end - h.onset) / (float) longest;
                float off = 0.0f;                         // how far it dies away unlike the others, in dB
                for (size_t step = 0; step < decays[i].size(); ++step)
                    off += std::abs (decays[i][step] - typicalDecay[step]) / (float) decays[i].size();
                // A hit with a clean attack can be cut from the drum stem, with all its highs: worth
                // some room.
                const int from = std::max (0, h.onset - preroll);
                const float clean = cleanLength (c, from, h.end - from) >= minClean ? 0.5f : 0.0f;
                const float score = room - 2.0f * h.before - off / 10.0f + clean;
                if (score > bestScore)
                {
                    bestScore = score;
                    best = loud[i];
                }
            }

            // Cut it out as it is: from 2 ms before the hit (faded in) to where its sound ends (5 ms
            // fade-out), before the next hit's lead-in if that swells up at its very end.
            const auto& h = hits[best];
            const int start = std::max (0, h.onset - preroll);
            const int length = endBeforeSwell (x, h.onset, h.end, h.peak, sr) - start;
            if (length <= preroll + fadeOut)
                continue;
            DrumSample sample;
            sample.sampleRate = sr;
            sample.audio.setSize (part.getNumChannels(), length);
            for (int ch = 0; ch < part.getNumChannels(); ++ch)
                sample.audio.copyFrom (ch, 0, part, ch, start, length);

            // Its clean stretch (at least the attack) from the drum stem, or the song where that's only
            // drums, then crossfaded into the part: they're the same audio, sample-aligned.
            if (int clean = cleanLength (c, start, length); clean >= minClean)
            {
                const bool song = onlyDrumsIn (start, clean);
                if (! song)
                    clean = std::min (clean, (h.onset - start) + stemAttack);
                const auto& source = song ? *sources.song : *sources.drums;
                sample.origin = song ? DrumSample::Origin::song : DrumSample::Origin::drums;
                const int fade = std::min (fadeOut, clean / 4);
                const int solid = clean < length ? clean - fade : length;
                for (int ch = 0; ch < sample.audio.getNumChannels(); ++ch)
                {
                    const float* from = source.getReadPointer (std::min (ch, source.getNumChannels() - 1), start);
                    float* to = sample.audio.getWritePointer (ch);
                    std::copy (from, from + solid, to);
                    for (int i = 0; i < fade && solid + i < length; ++i)
                    {
                        const float a = (float) (i + 1) / (float) (fade + 1);
                        to[solid + i] = (1.0f - a) * from[solid + i] + a * to[solid + i];
                    }
                }
                sample.cleanLength = clean;
            }
            const int fadeIn = h.onset - start;
            if (fadeIn > 0)
                sample.audio.applyGainRamp (0, fadeIn, 0.0f, 1.0f);
            sample.audio.applyGainRamp (length - fadeOut, fadeOut, 1.0f, 0.0f);

            sample.hitsStacked = (int) group.size();
            for (size_t k : group)
                sample.sourceHits.push_back (firstIndex + (int) k);
            result.kit[(size_t) drumClass].push_back (std::move (sample));
        }

        if (progress)
            progress ((float) (c + 1) / (float) numSplitParts);
    }

    // A pad fed by two parts (the cymbals: hi-hats and cymbals) lists its sounds the most frequent first.
    for (auto& pad : result.kit)
        std::stable_sort (pad.begin(), pad.end(), [] (auto& a, auto& b) { return a.hitsStacked > b.hitsStacked; });

    // All parts' hits in time order for the waveform, with the sounds' hit indices remapped.
    std::vector<int> order (result.hits.size());
    std::iota (order.begin(), order.end(), 0);
    std::stable_sort (order.begin(), order.end(), [&] (int a, int b) { return result.hits[(size_t) a].position < result.hits[(size_t) b].position; });
    std::vector<int> newIndex (order.size());
    std::vector<DetectedHit> sorted;
    sorted.reserve (order.size());
    for (size_t k = 0; k < order.size(); ++k)
    {
        newIndex[(size_t) order[k]] = (int) k;
        sorted.push_back (result.hits[(size_t) order[k]]);
    }
    result.hits = std::move (sorted);
    for (auto& variations : result.kit)
        for (auto& sample : variations)
            for (int& h : sample.sourceHits)
                h = newIndex[(size_t) h];
    return result;
}
} // namespace kitnap
