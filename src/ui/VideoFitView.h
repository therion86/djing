#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "audio/AudioServices.h"
#include "video/VideoManager.h"

namespace dj
{
/** Prüfen und Verschieben: Tonspur von Song und Video übereinander auf der Zeit des Songs, dazu das Bild zur Stelle, die das Deck gerade spielt. */
class VideoFitView : public juce::Component, public juce::SettableTooltipClient, private juce::Timer
{
public:
    VideoFitView (AudioServices&, std::int64_t track);
    ~VideoFitView() override;
    /** Zeigt dieses Video; leere Datei = keines. index = Stelle in der Liste des Songs. */
    void setVideo (const SongVideo&, int index);
    std::function<void (const SongVideo&, bool finished)> onChange;         // finished = Maus losgelassen
    std::function<void()> onAutomatic;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool hasPeaks() const { return ! songPeaks.empty(); }
    juce::Rectangle<int> getVideoLane() const { return videoLane; }

private:
    void timerCallback() override;
    int findDeck() const;
    double timeAt (float x) const { return from + (to - from) * (x - (float) songLane.getX()) / juce::jmax (1, songLane.getWidth()); }
    float xAt (double t) const    { return (float) songLane.getX() + (float) ((t - from) / (to - from)) * (float) songLane.getWidth(); }
    void show (double newFrom, double newTo);
    void showMenu (double time);
    void drawLane (juce::Graphics&, juce::Rectangle<int>, juce::Colour, bool isVideo) const;
    juce::String describe() const;

    AudioServices& audio;
    const std::int64_t track;
    juce::File song;
    double length = 1.0;
    SongVideo video, dragged;
    int index = 0;
    VideoManager::Peaks songPeaks, videoPeaks;
    juce::File peaksOf;
    double from = 0.0, to = 1.0, position = -1.0, dragFrom = 0.0;
    enum class Drag { none, pan, shiftAll, shiftPart } drag = Drag::none;
    int part = -1;
    juce::Rectangle<int> picture, info, songLane, videoLane;
    juce::Image image;
    juce::TextButton play { "ABSPIELEN" }, automatic { "Automatisch anpassen" }, whole { "Ganzer Song" };
};
}
