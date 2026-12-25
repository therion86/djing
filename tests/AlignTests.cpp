#include <juce_core/juce_core.h>
#include "audio/AudioAlign.h"
#include <numbers>

using namespace dj;

/** Song und Video aus derselben künstlichen Musik; das Video mit anderem Klang, Tempo und zusätzlichen Szenen. */
struct AlignTests : juce::UnitTest
{
    AlignTests() : UnitTest ("Tonspuren vergleichen") {}

    /** Zufällige Akkorde, vier je Sekunde. */
    static float music (double t, int seed)
    {
        if (t < 0.0) return 0.0f;
        const auto note = (int) (t * 4.0);
        juce::Random r (note * 7919 + seed);
        const double age = t * 4.0 - note;
        double x = 0.0;
        for (int i = 0; i < 4; ++i) x += std::sin (2.0 * std::numbers::pi * 220.0 * std::exp2 (r.nextInt (36) / 12.0) * t) * (0.3 + r.nextDouble());
        return (float) (x * 0.12 * std::exp (-2.0 * age));
    }

    static AudioSketch sketch (double seconds, double rate, const std::function<float (double)>& f)
    {
        AudioSketch::Builder b (rate);
        std::vector<float> block (1024);
        const auto total = (std::int64_t) (seconds * rate);
        for (std::int64_t i = 0; i < total; i += (int) block.size())
        {
            for (size_t k = 0; k < block.size(); ++k) block[k] = f ((double) (i + (std::int64_t) k) / rate);
            b.process (block.data(), block.data(), (int) block.size());
        }
        return b.finish();
    }

    void runTest() override
    {
        const std::atomic<bool> stop { false };
        const auto song = sketch (90.0, 11025.0, [] (double t) { return music (t, 1); });
        juce::Random noise (5);

        beginTest ("Vorspann, anderes Tempo, zusaetzliche Szene, Rauschen");
        // Video: 5 s Vorspann, Song bis 40 s, 12 s Szene, Rest; alles 1,66 % langsamer
        constexpr double speed = 1.0166;
        const auto video = sketch (112.0 * speed, 12000.0, [&] (double file)
        {
            const double t = file / speed;
            const float n = (noise.nextFloat() - 0.5f) * 0.03f;
            if (t < 5.0)  return music (t, 77) + n;
            if (t < 45.0) return music (t - 5.0, 1) * 0.5f + n;
            if (t < 57.0) return music (t, 78) + n;
            return music (t - 17.0, 1) * 0.5f + n;
        });
        const auto a = alignAudio (song, video, stop);
        expectWithinAbsoluteError (a.speed, speed, 0.0006);
        expect (a.matched > 0.8);
        expectEquals ((int) a.parts.size(), 2);
        if (a.parts.size() == 2)
        {
            expectWithinAbsoluteError (a.parts[0].video - a.parts[0].song * speed, 5.0 * speed, 0.06);
            expectWithinAbsoluteError (a.parts[1].song, 40.0, 0.35);
            expectWithinAbsoluteError (a.parts[1].video - a.parts[1].song * speed, 17.0 * speed, 0.08);
        }

        beginTest ("Gleiche Aufnahme ohne Unterschied");
        const auto same = alignAudio (song, song, stop);
        expect (same.parts.size() == 1 && juce::exactlyEqual (same.speed, 1.0) && std::abs (same.parts[0].video) < 0.02);

        beginTest ("Anderes Lied und Stille werden nicht zugeordnet");
        expect (alignAudio (song, sketch (90.0, 11025.0, [] (double t) { return music (t, 99); }), stop).parts.empty());
        expect (alignAudio (song, sketch (90.0, 11025.0, [] (double) { return 0.0f; }), stop).parts.empty());
        expect (alignAudio (song, {}, stop).parts.empty() && alignAudio ({}, song, stop).parts.empty());
    }
};
static AlignTests alignTests;
