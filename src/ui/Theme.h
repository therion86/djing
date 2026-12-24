#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "core/Text.h"

namespace dj
{
namespace colours
{
    const juce::Colour background { 0xff0b0d10 }, panel { 0xff14171c }, raised { 0xff20252d }, sunken { 0xff08090b },
                       outline { 0xff2c323b }, text { 0xffe8ebf0 }, dimText { 0xff8d97a5 }, accent { 0xff2fc4b2 }, warning { 0xffffb02e };
}

juce::Colour deckColour (int deck);
juce::Colour hotCueColour (int index);
juce::Font uiFont (float height, bool bold = false);

/** Panel-Hintergrund mit Titel; phase > 0 zeigt an, dass der Bereich noch nicht funktioniert. */
void drawPanel (juce::Graphics&, juce::Rectangle<int> bounds, const juce::String& title = {}, int phase = 0);
void drawEmptyHint (juce::Graphics&, juce::Rectangle<int> bounds, const juce::String& text);

class Theme : public juce::LookAndFeel_V4
{
public:
    Theme();
    void drawRotarySlider (juce::Graphics&, int x, int y, int w, int h, float pos, float start, float end, juce::Slider&) override;
    void drawLinearSlider (juce::Graphics&, int x, int y, int w, int h, float pos, float min, float max, juce::Slider::SliderStyle, juce::Slider&) override;
    void drawButtonBackground (juce::Graphics&, juce::Button&, const juce::Colour&, bool over, bool down) override;
    void drawButtonText (juce::Graphics&, juce::TextButton&, bool over, bool down) override;
    juce::Font getTextButtonFont (juce::TextButton&, int height) override;
};
}
