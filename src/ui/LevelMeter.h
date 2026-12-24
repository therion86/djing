#pragma once
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_gui_basics/juce_gui_basics.h>
#include "Theme.h"

namespace dj
{
/** Senkrechte Pegelanzeige, -48..+6 dBFS, mit Clip-Anzeige (2 s). */
class LevelMeter : public juce::Component
{
public:
    LevelMeter() { setInterceptsMouseClicks (false, false); }

    void push (float peak, bool clip)
    {
        const float db = juce::Decibels::gainToDecibels (peak, -60.0f);
        const float newLevel = juce::jmax (db, level - 1.2f);       // schneller Anstieg, ruhiger Abfall
        const auto now = juce::Time::getMillisecondCounter();
        if (clip)
            clipUntil = now + 2000;
        const bool newClip = clipUntil != 0 && now < clipUntil;
        if (std::abs (newLevel - level) > 0.05f || newClip != clipping)
        {
            level = newLevel;
            clipping = newClip;
            repaint();
        }
    }

    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().toFloat();
        g.setColour (clipping ? juce::Colours::red : colours::sunken);
        g.fillRect (area.removeFromTop (5.0f));
        area.removeFromTop (1.0f);
        g.setColour (colours::sunken);
        g.fillRect (area);

        const auto part = [&] (float fromDb, float toDb, juce::Colour c)
        {
            const float top = juce::jmin (level, toDb);
            if (top <= fromDb) return;
            const auto y = [&] (float db) { return area.getBottom() - area.getHeight() * juce::jlimit (0.0f, 1.0f, (db + 48.0f) / 54.0f); };
            g.setColour (c);
            g.fillRect (area.withTop (y (top)).withBottom (y (fromDb)));
        };
        part (-48.0f, -9.0f, colours::accent);
        part (-9.0f, 0.0f, colours::warning);
        part (0.0f, 6.0f, juce::Colours::red);
    }

private:
    float level = -60.0f;
    juce::uint32 clipUntil = 0;
    bool clipping = false;
};
}
