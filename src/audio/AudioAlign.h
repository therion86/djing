#pragma once
#include "Dsp.h"
#include <juce_core/juce_core.h>
#include <atomic>
#include <vector>

namespace dj
{
/** Kurzfassung einer Tonspur zum Zeichnen und Vergleichen. */
struct AudioSketch
{
    static constexpr int perSecond = 100;
    std::vector<std::uint8_t> peaks;        // 0..255 je Hundertstelsekunde
    std::vector<float> low;                 // Mono, nur der untere Frequenzbereich, für den Vergleich
    double lowRate = 0.0;
    double seconds() const { return (double) peaks.size() / perSecond; }

    /** Liest die ganze Datei, auch die Tonspur eines Videos. Nur im Hintergrund aufrufen. Leer bei Fehler oder Abbruch. */
    static AudioSketch read (const juce::File&, const std::atomic<bool>& stop, juce::String& error);

    class Builder;
};

class AudioSketch::Builder
{
public:
    explicit Builder (double sampleRate);
    void process (const float* left, const float* right, int n);
    AudioSketch finish() { return std::move (sketch); }
private:
    const double rate;
    const int step;
    dsp::Biquad lowpass[2];
    AudioSketch sketch;
    float peak = 0.0f;
    std::int64_t samples = 0;
    int since = 0;
};

/** Ab song (Sekunden im Song) läuft das Video ab video (Sekunden in der Datei). */
struct AlignedPart { double song = 0.0, video = 0.0; };

struct Alignment
{
    std::vector<AlignedPart> parts;         // nach Songzeit; leer = keine Übereinstimmung gefunden
    double speed = 1.0;                     // Sekunden im Video je Sekunde im Song; alte Fernsehvideos laufen oft etwas anders
    double matched = 0.0;                   // Anteil des Songs, der im Video wiedergefunden wurde, 0..1
};

/**
    Findet die Stellen eines Songs in der Tonspur seines Videos. Dieselbe Aufnahme ist nötig, andere Lautstärke, Klangregelung oder
    Kompression und bis zu 8 % anderes Tempo stören nicht.
    Zusätzliche oder fehlende Szenen ergeben mehrere Teile.
*/
Alignment alignAudio (const AudioSketch& song, const AudioSketch& video, const std::atomic<bool>& stop);
}
