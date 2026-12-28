#include "Theme.h"

namespace dj
{
juce::Colour deckColour (int deck)
{
    static const juce::Colour c[] { juce::Colour (0xff25b4f0), juce::Colour (0xffff8a24), juce::Colour (0xff55d07a), juce::Colour (0xffd667e6) };
    return c[juce::jlimit (0, 3, deck)];
}

juce::Colour hotCueColour (int i)
{
    static const juce::uint32 c[] { 0xff4ade80, 0xfffacc15, 0xfffb923c, 0xfff87171, 0xfff472b6, 0xffa78bfa, 0xff60a5fa, 0xff2dd4bf };
    return juce::Colour (c[juce::jlimit (0, 7, i)]);
}

juce::Font uiFont (float height, bool bold)
{
    return juce::Font (juce::FontOptions ("Segoe UI", height, bold ? juce::Font::bold : juce::Font::plain));
}

void drawPanel (juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& title, int phase)
{
    g.setColour (colours::panel);
    g.fillRoundedRectangle (bounds.toFloat(), 4.0f);
    g.setColour (colours::outline);
    g.drawRoundedRectangle (bounds.toFloat().reduced (0.5f), 4.0f, 1.0f);

    auto header = bounds.reduced (8, 0).removeFromTop (22);
    if (phase > 0)
    {
        g.setColour (colours::warning.withAlpha (0.8f));
        g.setFont (uiFont (11.0f));
        g.drawText ("Phase " + juce::String (phase), header.removeFromRight (52), juce::Justification::centredRight);
    }
    g.setColour (colours::dimText);
    g.setFont (uiFont (12.0f, true));
    g.drawText (title, header, juce::Justification::centredLeft);
}

void drawEmptyHint (juce::Graphics& g, juce::Rectangle<int> bounds, const juce::String& text)
{
    g.setColour (colours::dimText.withAlpha (0.8f));
    g.setFont (uiFont (13.0f));
    g.drawFittedText (text, bounds.reduced (6), juce::Justification::centred, 3);
}

Theme::Theme()
    : LookAndFeel_V4 (ColourScheme (colours::background, colours::raised, colours::panel, colours::outline, colours::text,
                                    colours::raised, colours::background, colours::accent, colours::text))
{
    setDefaultSansSerifTypefaceName ("Segoe UI");
    setColour (juce::TextButton::buttonColourId, colours::raised);
    setColour (juce::TextButton::buttonOnColourId, colours::accent);
    setColour (juce::TextButton::textColourOffId, colours::text);
    setColour (juce::TextButton::textColourOnId, colours::background);
    setColour (juce::TooltipWindow::backgroundColourId, colours::raised);
    setColour (juce::TooltipWindow::textColourId, colours::text);
    setColour (juce::TextEditor::backgroundColourId, colours::sunken);
    setColour (juce::TextEditor::highlightColourId, colours::accent);        // markierter Text ist dunkel
    setColour (juce::TextEditor::focusedOutlineColourId, colours::accent);
    setColour (juce::ListBox::backgroundColourId, colours::sunken);
    setColour (juce::TableHeaderComponent::backgroundColourId, colours::raised);
    setColour (juce::TableHeaderComponent::textColourId, colours::dimText);
    setColour (juce::TableHeaderComponent::outlineColourId, colours::outline);
}

void Theme::drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float start, float end, juce::Slider& s)
{
    const float alpha = s.isEnabled() ? 1.0f : 0.35f;
    const auto area = juce::Rectangle<int> (x, y, w, h).toFloat();
    const float radius = juce::jmin (area.getWidth(), area.getHeight()) * 0.5f - 2.0f;
    if (radius < 4.0f)
        return;

    const auto centre = area.getCentre();
    const float angle = start + pos * (end - start);
    const float origin = s.getMinimum() < 0.0 ? (start + end) * 0.5f : start;
    const juce::PathStrokeType stroke (2.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    juce::Path track, valueArc;
    track.addCentredArc (centre.x, centre.y, radius, radius, 0.0f, start, end, true);
    g.setColour (colours::outline.withMultipliedAlpha (alpha));
    g.strokePath (track, stroke);

    valueArc.addCentredArc (centre.x, centre.y, radius, radius, 0.0f, juce::jmin (origin, angle), juce::jmax (origin, angle), true);
    g.setColour (s.findColour (juce::Slider::rotarySliderFillColourId).withMultipliedAlpha (alpha));
    g.strokePath (valueArc, stroke);

    g.setColour (colours::raised.brighter (0.12f).withMultipliedAlpha (alpha));
    g.fillEllipse (juce::Rectangle<float> (radius * 1.44f, radius * 1.44f).withCentre (centre));
    g.setColour (colours::text.withMultipliedAlpha (alpha));
    g.drawLine ({ centre.getPointOnCircumference (radius * 0.25f, angle), centre.getPointOnCircumference (radius * 0.68f, angle) }, 2.0f);
}

void Theme::drawLinearSlider (juce::Graphics& g, int x, int y, int w, int h, float pos, float, float, juce::Slider::SliderStyle, juce::Slider& s)
{
    const float alpha = s.isEnabled() ? 1.0f : 0.35f;
    const auto area = juce::Rectangle<int> (x, y, w, h).toFloat();
    const bool vertical = s.isVertical();

    g.setColour (colours::sunken);
    g.fillRoundedRectangle (vertical ? area.withSizeKeepingCentre (5.0f, area.getHeight()) : area.withSizeKeepingCentre (area.getWidth(), 5.0f), 2.5f);
    g.setColour (colours::outline.withMultipliedAlpha (alpha));
    if (juce::approximatelyEqual (s.getMinimum(), -s.getMaximum()))
        g.fillRect (vertical ? area.withSizeKeepingCentre (18.0f, 1.0f) : area.withSizeKeepingCentre (1.0f, 18.0f));

    const auto cap = vertical ? juce::Rectangle<float> (juce::jmin (26.0f, area.getWidth()), 13.0f).withCentre ({ area.getCentreX(), pos })
                              : juce::Rectangle<float> (13.0f, juce::jmin (24.0f, area.getHeight())).withCentre ({ pos, area.getCentreY() });
    g.setColour (colours::raised.brighter (0.25f).interpolatedWith (colours::panel, 1.0f - alpha));
    g.fillRoundedRectangle (cap, 2.0f);
    g.setColour (s.findColour (juce::Slider::thumbColourId).withMultipliedAlpha (alpha));
    g.fillRect (vertical ? cap.withSizeKeepingCentre (cap.getWidth() - 6.0f, 2.0f) : cap.withSizeKeepingCentre (2.0f, cap.getHeight() - 6.0f));
}

void Theme::drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& base, bool over, bool down)
{
    auto c = base;
    if (! b.isEnabled())   c = c.withMultipliedAlpha (0.45f);
    else if (down)         c = c.brighter (0.25f);
    else if (over)         c = c.brighter (0.1f);

    const auto r = b.getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (c);
    g.fillRoundedRectangle (r, 3.0f);
    g.setColour (colours::outline.withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
    g.drawRoundedRectangle (r, 3.0f, 1.0f);
}

void Theme::drawButtonText (juce::Graphics& g, juce::TextButton& b, bool, bool)
{
    // Schmalere Ränder als im JUCE-Standard, damit kurze Beschriftungen auch in kleinen Tasten passen.
    g.setFont (getTextButtonFont (b, b.getHeight()));
    g.setColour (b.findColour (b.getToggleState() ? juce::TextButton::textColourOnId : juce::TextButton::textColourOffId)
                     .withMultipliedAlpha (b.isEnabled() ? 1.0f : 0.5f));
    g.drawText (b.getButtonText(), b.getLocalBounds().reduced (1, 0), juce::Justification::centred, true);
}

juce::Font Theme::getTextButtonFont (juce::TextButton&, int height)
{
    return uiFont (juce::jlimit (10.0f, 14.0f, (float) height * 0.58f), true);
}
}
