#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "audio/DeckEngine.h"

namespace dj
{
/** Was sich in den Wellenformen bewegt. Frames des Tracks. */
struct DeckView
{
    double frame = 0.0, cueFrame = 0.0, loopStart = -1.0, loopEnd = -1.0;
    bool loopActive = false;
    std::uint32_t revision = 0;         // Grid oder Hot Cues geändert
    bool operator== (const DeckView&) const = default;
};

/** Stand eines Decks, zwischen zwei Audioblöcken hochgerechnet, damit die Wellenform gleichmäßig läuft. */
DeckView currentView (const DeckEngine::Position&, const Track&);

/** Gilt für alle Wellenformen: Farbe des Decks, Lautstärke (grün, gelb, rot) oder Frequenzen (Bass, Mitten, Höhen). */
enum class WaveColours { deck, loudness, bands };
void setWaveColours (WaveColours);

/** Laufende Wellenform mit fester Abspielposition in der Mitte. Ziehen scratcht, Mausrad zoomt. */
class WaveformView : public juce::Component
{
public:
    WaveformView (DeckEngine&, juce::Colour);
    void setTrack (std::shared_ptr<Track>);
    void update (const DeckView&);
    /** Breite je Zeit; 1 / Tempo ergibt einen Maßstab in echter Zeit. */
    void setStretch (double);
    void setZoom (int);
    std::function<void (int)> onZoom;           // ersetzt das eigene Zoomen mit dem Mausrad

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    struct Zoom { int pixelsPerColumn, binsPerColumn; };
    static constexpr std::array<Zoom, 6> zooms { { { 6, 1 }, { 3, 1 }, { 2, 1 }, { 1, 1 }, { 1, 2 }, { 1, 4 } } };
    void drawGrid (juce::Graphics&, double position, double ppb) const;
    double pixelsPerBin() const { return stretch * (double) zooms[(size_t) zoom].pixelsPerColumn / zooms[(size_t) zoom].binsPerColumn; }

    DeckEngine& engine;
    const juce::Colour colour;
    std::shared_ptr<Track> track;
    DeckView view;
    double dragStart = 0.0;
    bool scratching = false;
    double stretch = 1.0;
    int zoom = 2, bins = 0;
};

/** Gesamter Track. Klicken oder Ziehen springt. */
class OverviewView : public juce::Component
{
public:
    OverviewView (DeckEngine&, juce::Colour);
    void setTrack (std::shared_ptr<Track>);
    void update (const DeckView&);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent& e) override { seekTo (e); }
    void mouseDrag (const juce::MouseEvent& e) override { seekTo (e); }

private:
    void seekTo (const juce::MouseEvent&);
    void renderImage (float scale);

    DeckEngine& engine;
    const juce::Colour colour;
    std::shared_ptr<Track> track;
    juce::Image image;
    int imageBins = -1, lastX = -1;
    WaveColours imageColours = WaveColours::deck;
    DeckView view;
};
}
