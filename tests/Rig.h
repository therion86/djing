#pragma once
#include "audio/AudioEngine.h"
#include "core/ControlCatalog.h"

extern thread_local bool forbidAllocation;
extern std::atomic<int> forbiddenAllocations;

namespace testing
{
using namespace dj;
inline constexpr double pi2 = 2.0 * std::numbers::pi;

inline std::shared_ptr<Track> makeTrack (double rate, double seconds, const std::function<float (double t)>& f)
{
    const int n = (int) (rate * seconds);
    auto t = std::make_shared<Track> (juce::File::getCurrentWorkingDirectory().getChildFile ("synth.wav"), rate, n);
    std::vector<float> data ((size_t) n);
    for (int i = 0; i < n; ++i) data[(size_t) i] = f (i / rate);
    t->append (data.data(), data.data(), n);
    t->finish();
    return t;
}

struct Rig
{
    explicit Rig (double rate = 48000.0)
    {
        registerAllControls (registry);
        engine = std::make_unique<AudioEngine> (registry);
        engine->setRouting ({ 0, 1 });
        engine->prepare (rate);
    }

    Control& c (const juce::String& id) { return registry.get (id); }

    /** Rendert n Frames auf 4 Kanälen. */
    std::array<std::vector<float>, 4> run (int n, int block = 480)
    {
        std::array<std::vector<float>, 4> out;
        for (auto& o : out) o.resize ((size_t) n);
        for (int pos = 0; pos < n; pos += block)
        {
            float* ptr[4];
            for (size_t ch = 0; ch < 4; ++ch) ptr[ch] = out[ch].data() + pos;
            forbidAllocation = true;
            engine->process (ptr, 4, std::min (block, n - pos));
            forbidAllocation = false;
        }
        return out;
    }

    ControlRegistry registry;
    std::unique_ptr<AudioEngine> engine;
};

/** Amplitude einer Frequenz (Korrelation, ab start). */
inline double level (const std::vector<float>& x, double freq, double rate, size_t start = 0)
{
    // Ganze Zahl von Perioden auswerten
    const double period = rate / freq;
    const size_t n = (size_t) (std::floor ((double) (x.size() - start) / period) * period);
    double s = 0, c = 0;
    for (size_t i = 0; i < n; ++i)
    {
        s += x[start + i] * std::sin (pi2 * freq * (double) i / rate);
        c += x[start + i] * std::cos (pi2 * freq * (double) i / rate);
    }
    return 2.0 * std::sqrt (s * s + c * c) / (double) n;
}

inline double peakOf (const std::vector<float>& x, size_t start = 0)
{
    float p = 0;
    for (size_t i = start; i < x.size(); ++i) p = std::max (p, std::abs (x[i]));
    return p;
}

inline double toDb (double v) { return 20.0 * std::log10 (std::max (v, 1.0e-9)); }

}
