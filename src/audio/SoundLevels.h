#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include "core/ControlRegistry.h"
#include <array>
#include <atomic>

namespace dj
{
/** Was das Licht von der Musik hört, je 0 bis 1 und an den Song angepasst.
    Bass, Mitten, Höhen: Schläge, also plötzliche Anstiege in diesem Bereich, danach abklingend. Ein durchgehender Ton leuchtet nicht dauerhaft.
    Fehlen Schläge länger als eine Sekunde (Intro, Break), folgen Bass und Mitten gedämpft dem Gesamtpegel, damit das Licht nicht stehen bleibt.
    Gesamt: Pegel zwischen der leisesten und der lautesten Stelle der letzten Sekunden.
    process() läuft im Audio-Thread ohne Sperren und Speicheranforderung, read() überall. */
class SoundLevels
{
public:
    enum Band { bass, mids, highs, total, numBands };
    using Levels = std::array<double, numBands>;

    explicit SoundLevels (ControlRegistry&);
    void prepare (double sampleRate);
    void process (const float* left, const float* right, int n) noexcept;
    /** free = false: höchstens drei Anstiege je Sekunde, für Licht ohne Strobe-Freigabe. Ohne laufendes Audio alles null. */
    Levels read (bool free) const noexcept;

private:
    void finishWindow() noexcept;
    struct BandState
    {
        double energy = 0.0;                    // Summe der Quadrate im laufenden Fenster
        std::array<double, 2> energies {};      // vorige Fenster
        std::array<double, 6> recent {};        // Lautstärken der letzten 60 ms
        double loudest = 0.0;                   // so laut ist es gerade höchstens
        double strongest = 0.0;                 // so kräftig sind die Schläge gerade
        double floorDb = 0.0, ceilingDb = 0.0;  // Bereich der Pegelanzeige
        double level = 0.0, calm = 0.0;
        double sinceHit = 0.0;                  // Sekunden seit dem letzten Schlag
        double sinceRise = 1.0;                 // Sekunden seit Beginn des letzten Anstiegs von calm
        bool rising = false;
    };
    double hit (BandState&, double loudness, double floor) const noexcept;
    double meter (BandState&, double loudness) const noexcept;
    const Control &sensitivity, &fall;
    std::array<BandState, numBands> bands;
    juce::IIRFilter low, midLow, midHigh, high;
    int window = 480, filled = 0;               // 10 ms
    std::array<std::atomic<float>, numBands> publishedFree {}, publishedCalm {};
    std::atomic<juce::uint32> publishedAt { 0 };
};
}
