#pragma once
#include <juce_graphics/juce_graphics.h>
#include "Gpu.h"

namespace dj
{
bool isVideoFile (const juce::File&);
bool isPictureFile (const juce::File&);
inline bool isVisualFile (const juce::File& f) { return isVideoFile (f) || isPictureFile (f); }

/**
    Bild oder stummes Video. Ein eigener Thread dekodiert voraus; der Render-Thread fragt nach dem Bild zu einer Zeit.
    Die Zeit gibt immer der Aufrufer vor: Damit folgt ein Video exakt einem Song, auch bei Pitch, Loops und Sprüngen.
    Bei Schleifen läuft die Zeit einfach weiter, der Übergang wird vorausdekodiert.
*/
class ClipPlayer
{
public:
    struct Range
    {
        double in = 0.0, out = 0.0;         // Sekunden; out <= in = bis zum Ende
        bool loop = true;
        bool operator== (const Range&) const = default;
    };
    struct Frame
    {
        ID3D11ShaderResourceView* view = nullptr;   // gültig bis zum nächsten frameAt()
        float aspect = 1.0f;
        int quarterTurns = 0;                       // Drehung laut Datei (Handyvideos)
        double time = 0.0;                          // Beginn des gelieferten Bildes
    };

    ClipPlayer (std::shared_ptr<Gpu>, const juce::File&, Range, int maxHeight = 1080);
    ~ClipPlayer();                                  // wartet nicht auf den Dekoder

    /** Neuestes verfügbares Bild für diese Zeit. view == nullptr: noch nichts da oder außerhalb eines Clips ohne Schleife. */
    Frame frameAt (double seconds);

    bool isReady() const;
    double getDuration() const;                     // 0, solange unbekannt; Bilder: 0
    juce::String getError() const;
    int getSeekCount() const;

    /** Wartet beim Beenden, bis alle Dekoder-Threads fertig sind. */
    static bool waitForThreads (int ms);

private:
    struct Shared;
    std::shared_ptr<Shared> shared;
};

/** Länge in Sekunden, 0 bei Bildern und unlesbaren Dateien. */
double getVideoDuration (const juce::File&);

/** Standbild für die Clip-Matrix; langsam, nur im Hintergrund aufrufen. */
juce::Image makeThumbnail (const juce::File&, int width, int height);
}
