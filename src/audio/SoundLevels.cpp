#include "SoundLevels.h"
#include <algorithm>
#include <cmath>

namespace dj
{
namespace
{
constexpr double windowSeconds = 0.01, minimumGap = 0.34, quietest = 0.004;
double forget (double halfLife) { return std::exp2 (-windowSeconds / halfLife); }
}

SoundLevels::SoundLevels (ControlRegistry& r) : sensitivity (r.get ("light.sound.gain")), fall (r.get ("light.sound.fall")) { prepare (48000.0); }

void SoundLevels::prepare (double rate)
{
    window = juce::jmax (1, juce::roundToInt (rate * windowSeconds));
    filled = 0;
    bands = {};
    low.setCoefficients (juce::IIRCoefficients::makeLowPass (rate, 120.0));
    midLow.setCoefficients (juce::IIRCoefficients::makeHighPass (rate, 350.0));
    midHigh.setCoefficients (juce::IIRCoefficients::makeLowPass (rate, 2500.0));
    high.setCoefficients (juce::IIRCoefficients::makeHighPass (rate, 6000.0));
    for (auto* f : { &low, &midLow, &midHigh, &high }) f->reset();
}

void SoundLevels::process (const float* left, const float* right, int n) noexcept
{
    const auto keep = [this] (Band b, float v) { bands[(size_t) b].energy += (double) v * v; };
    for (int i = 0; i < n; ++i)
    {
        const float x = 0.5f * (left[i] + right[i]);
        keep (bass, low.processSingleSampleRaw (x));
        keep (mids, midHigh.processSingleSampleRaw (midLow.processSingleSampleRaw (x)));
        keep (highs, high.processSingleSampleRaw (x));
        keep (total, x);
        if (++filled >= window) { filled = 0; finishWindow(); }
    }
}

/** Stärke eines Schlags: Anstieg gegenüber der leisesten Stelle der letzten 60 ms, gemessen an den kräftigsten Schlägen der letzten Sekunden. */
double SoundLevels::hit (BandState& s, double loudness, double floor) const noexcept
{
    const double before = *std::min_element (s.recent.begin(), s.recent.end());
    std::copy (s.recent.begin() + 1, s.recent.end(), s.recent.begin());
    s.recent.back() = loudness;
    s.loudest = juce::jmax (s.loudest * forget (4.0), loudness, floor);
    const double rise = juce::jmax (0.0, loudness - before);
    s.strongest = juce::jmax (s.strongest * forget (2.5), rise, s.loudest * 0.2);
    const double strength = rise / s.strongest, threshold = juce::jmap (sensitivity.get(), 0.85, 0.15);
    return strength < threshold ? 0.0 : 0.6 + 0.4 * (strength - threshold) / (1.0 - threshold);
}

double SoundLevels::meter (BandState& s, double loudness) const noexcept
{
    constexpr double smallestRange = 9.0;
    if (loudness < quietest) return 0.0;
    const double db = 20.0 * std::log10 (loudness);
    const double slow = forget (6.0);
    if (s.loudest <= 0.0) { s.loudest = loudness; s.ceilingDb = db; s.floorDb = db - smallestRange; }
    s.ceilingDb = db > s.ceilingDb ? db : db + (s.ceilingDb - db) * slow;
    s.floorDb = db < s.floorDb ? db + (s.floorDb - db) * 0.9 : db + (s.floorDb - db) * slow;
    const double range = juce::jmax (smallestRange, s.ceilingDb - s.floorDb);
    const double x = juce::jlimit (0.0, 1.0, 1.0 - (s.ceilingDb - db) / range);
    return std::pow (x, std::exp2 (2.0 - 3.0 * sensitivity.get()));
}

void SoundLevels::finishWindow() noexcept
{
    const double decay = std::exp (-windowSeconds / juce::jmax (0.01, fall.get()));
    double mix = 0.0, mixLevel = 0.0;
    for (int b = numBands; --b >= 0;)           // total zuerst, die anderen messen sich daran
    {
        auto& s = bands[(size_t) b];
        // Tiefe Töne brauchen drei Fenster, damit eine Schwingung ganz hineinpasst.
        const double energy = b == bass ? (s.energy + s.energies[0] + s.energies[1]) / 3.0 : (s.energy + s.energies[0]) / 2.0;
        s.energies = { s.energy, s.energies[0] };
        s.energy = 0.0;
        const double loudness = std::sqrt (energy / window);
        if (b == total) mix = juce::jmax (mix, s.recent[0] = juce::jmax (loudness, s.recent[0] * forget (4.0)));
        // Ein leises Band wird nicht beliebig aufgeblasen, sonst flackert im Break das Rauschen.
        const double floor = juce::jmax (quietest, mix * (b == bass ? 0.15 : b == mids ? 0.1 : 0.03));
        double target = b == total ? meter (s, loudness) : hit (s, loudness, floor);
        if (b == total) mixLevel = target;
        s.sinceHit = target > 0.0 ? 0.0 : s.sinceHit + windowSeconds;
        if (b == bass || b == mids)
            target = juce::jmax (target, 0.6 * mixLevel * juce::jlimit (0.0, 1.0, (s.sinceHit - 1.0) / 1.0));
        s.level = juce::jmax (target, s.level * decay);

        // Ruhige Fassung: Ein neuer Anstieg beginnt frühestens eine Drittelsekunde nach dem vorigen, bis dahin steht der Wert.
        // Schwache Schläge müssen etwas länger warten, damit sie dem nächsten kräftigen nicht den Platz wegnehmen.
        s.sinceRise += windowSeconds;
        if (target > s.calm)
        {
            const double needed = b == total ? s.calm + 0.15 : juce::jmax (s.calm + 0.15, juce::jmap (juce::jlimit (0.0, 1.0, (s.sinceRise - minimumGap) / 0.5), 0.85, 0.0));
            if (! s.rising && s.sinceRise >= minimumGap && target >= needed) { s.rising = true; s.sinceRise = 0.0; }
            if (s.rising) s.calm = target;
        }
        else
        {
            const double next = juce::jmax (target, s.calm * decay);
            if (next < s.calm) s.rising = false;
            s.calm = next;
        }
        publishedFree[(size_t) b].store ((float) s.level, std::memory_order_relaxed);
        publishedCalm[(size_t) b].store ((float) s.calm, std::memory_order_relaxed);
    }
    publishedAt.store (juce::Time::getMillisecondCounter(), std::memory_order_relaxed);
}

SoundLevels::Levels SoundLevels::read (bool free) const noexcept
{
    Levels l {};
    if (juce::Time::getMillisecondCounter() - publishedAt.load (std::memory_order_relaxed) > 300) return l;
    for (size_t b = 0; b < numBands; ++b) l[b] = (free ? publishedFree : publishedCalm)[b].load (std::memory_order_relaxed);
    return l;
}
}
