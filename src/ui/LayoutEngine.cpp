#include "LayoutEngine.h"

namespace dj
{
LayoutResult computeLayout (juce::Rectangle<int> area, const LayoutState& s)
{
    constexpr int gap = 4, splitter = 6;
    LayoutResult r;

    r.topBar = area.removeFromTop (42);
    r.statusBar = area.removeFromBottom (24);
    area = area.reduced (gap, 0);

    // Wellenformen untereinander nur, wenn Decks und Bibliothek ihre Mindesthöhe behalten.
    const int row = juce::jlimit (34, 60, area.getHeight() / 16), wanted = row * (s.fourDecks ? 3 : 2);
    const int needed = (s.effects ? 64 + gap : 0) + minDeckAreaHeight + (s.library || s.video ? splitter + minLowerHeight : gap);
    const int waves = s.waves && area.getHeight() - needed >= wanted + gap ? wanted + gap : 0;

    if (s.library || s.video)
    {
        const int available = area.getHeight() - (s.effects ? 64 + gap : 0) - minDeckAreaHeight - splitter - waves;
        auto lower = area.removeFromBottom (juce::jlimit (minLowerHeight, juce::jmax (minLowerHeight, available), s.lowerHeight));
        r.lowerSplitter = area.removeFromBottom (splitter);

        if (s.library && s.video)
        {
            const int width = lower.getWidth() - splitter;
            r.video = lower.removeFromRight (juce::roundToInt (width * juce::jlimit (0.3, 0.7, s.videoShare)));
            r.videoSplitter = lower.removeFromRight (splitter);
            r.library = lower;
        }
        else
        {
            (s.library ? r.library : r.video) = lower;
        }
    }
    else
    {
        area.removeFromBottom (gap);
    }

    if (s.effects)
    {
        r.effects = area.removeFromTop (64);
        area.removeFromTop (gap);
    }

    if (waves > 0)
    {
        r.waves = area.removeFromTop (wanted);
        area.removeFromTop (gap);
    }

    auto left = area, right = area;
    if (s.mixer)
    {
        const int strip = juce::jlimit (80, 104, area.getWidth() / 18);
        r.mixer = area.withSizeKeepingCentre (strip * (s.fourDecks ? 4 : 2) + 96, area.getHeight());
        left.setRight (r.mixer.getX() - gap);
        right.setLeft (r.mixer.getRight() + gap);
    }
    else
    {
        left.setRight (area.getCentreX() - gap / 2);
        right.setLeft (area.getCentreX() + gap / 2);
    }

    if (s.fourDecks)
    {
        const int h = (area.getHeight() - gap) / 2;
        r.decks = { left.removeFromTop (h), right.removeFromTop (h), left.withTrimmedTop (gap), right.withTrimmedTop (gap) };
    }
    else
    {
        r.decks[0] = left;
        r.decks[1] = right;
    }
    return r;
}
}
