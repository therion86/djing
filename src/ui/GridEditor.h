#pragma once
#include "audio/AudioServices.h"
#include <juce_gui_basics/juce_gui_basics.h>

namespace dj
{
/** Tempo und Beatgrid von Hand korrigieren. Erscheint als Sprechblase am Deck. */
class GridEditor : public juce::Component, private juce::Timer
{
public:
    GridEditor (AudioServices&, int deck);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void setBpm (double);
    void shift (double seconds);
    void beatOneHere();
    void tap();

    AudioServices& audio;
    const int deck;
    juce::TextEditor bpm;
    juce::TextButton tapButton { "TAP" }, half { "/2" }, twice { "x2" }, here { "Beat 1 hier" }, analyze { "Neu analysieren" };
    juce::TextButton shifts[4] { juce::TextButton ("-10 ms"), juce::TextButton ("-1 ms"), juce::TextButton ("+1 ms"), juce::TextButton ("+10 ms") };
    std::vector<double> taps;
};
}
