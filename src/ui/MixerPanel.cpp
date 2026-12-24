#include "MixerPanel.h"
#include "Theme.h"
#include "core/ControlCatalog.h"
#include "core/Text.h"

namespace dj
{
using Style = BoundSlider::Style;

struct MixerPanel::Strip : juce::Component
{
    Strip (ControlRegistry& r, int d)
        : deck (d), c (deckColour (d)),
          gain (r, channelId (d, "gain"), "GAIN", c, Style::knob), high (r, channelId (d, "eq.high"), "HIGH", c, Style::knob),
          mid (r, channelId (d, "eq.mid"), "MID", c, Style::knob), low (r, channelId (d, "eq.low"), "LOW", c, Style::knob),
          filter (r, channelId (d, "filter"), "FILTER", c, Style::knob), fader (r, channelId (d, "fader"), {}, c, Style::vertical),
          killHigh (r, channelId (d, "kill.high"), "K", c), killMid (r, channelId (d, "kill.mid"), "K", c), killLow (r, channelId (d, "kill.low"), "K", c),
          cue (r, channelId (d, "cue"), "CUE", c), side (r, channelId (d, "xfader"), {}, c)
    {
        for (auto* child : std::initializer_list<juce::Component*> { &gain, &high, &mid, &low, &filter, &fader, &killHigh, &killMid, &killLow, &cue, &side, &meter })
            addAndMakeVisible (child);
        const auto show = [this] (double v) { side.setButtonText (v < 0.5 ? "< X" : v > 1.5 ? "X >" : "-"); };
        show (r.get (channelId (d, "xfader")).get());
        sideSubscription = r.subscribe (channelId (d, "xfader"), show);
        side.setTooltip (T8 ("Seite am Crossfader: links, rechts oder - (nicht am Crossfader)"));
    }

    void setExternal (bool external)
    {
        for (auto* child : std::initializer_list<juce::Component*> { &fader, &cue, &side })
            child->setEnabled (! external);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (3, 0);
        area.removeFromTop (20);
        auto buttons = area.removeFromBottom (24);
        side.setBounds (buttons.removeFromRight (32));
        buttons.removeFromRight (3);
        cue.setBounds (buttons);
        area.removeFromBottom (4);

        auto faderColumn = area.removeFromRight (30);
        faderColumn.removeFromTop (4);
        meter.setBounds (faderColumn.removeFromRight (6));
        faderColumn.removeFromRight (2);
        fader.setBounds (faderColumn);

        const int h = juce::jmin (74, area.getHeight() / 5);
        const auto place = [&] (BoundSlider& knob, BoundButton* kill)
        {
            auto row = area.removeFromTop (h);
            auto killArea = row.removeFromRight (16);
            knob.setBounds (row.reduced (0, 1));
            if (kill != nullptr)
                kill->setBounds (killArea.withSizeKeepingCentre (16, 18));
        };
        place (gain, nullptr);
        place (high, &killHigh);
        place (mid, &killMid);
        place (low, &killLow);
        place (filter, nullptr);
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (c);
        g.fillRect (getLocalBounds().removeFromTop (2).reduced (4, 0));
        g.setFont (uiFont (13.0f, true));
        g.drawText (deckLetter (deck), getLocalBounds().removeFromTop (20), juce::Justification::centred);
    }

    const int deck;
    const juce::Colour c;
    BoundSlider gain, high, mid, low, filter, fader;
    BoundButton killHigh, killMid, killLow, cue, side;
    LevelMeter meter;
    ControlRegistry::Subscription sideSubscription;
};

MixerPanel::MixerPanel (ControlRegistry& r, MixerEngine& e)
    : engine (e), master (r, "mixer.master", "MASTER", colours::accent, Style::knob), booth (r, "mixer.booth", "BOOTH", colours::accent, Style::knob), phones (r, "mixer.phones", "PHONES", colours::accent, Style::knob),
      cueMix (r, "mixer.cuemix", "CUE MIX", colours::accent, Style::knob), curve (r, "mixer.crossfader.curve", "X-KURVE", colours::accent, Style::knob),
      crossfader (r, "mixer.crossfader", {}, colours::accent, Style::horizontal), limiter (r, "mixer.limiter", "LIMIT", colours::accent)
{
    for (int d = 0; d < numDecks; ++d)
        addChildComponent (*strips.emplace_back (std::make_unique<Strip> (r, d)));
    for (auto* child : std::initializer_list<juce::Component*> { &master, &booth, &phones, &cueMix, &curve, &crossfader, &limiter, &masterLeft, &masterRight })
        addAndMakeVisible (child);
    setFourDecks (false);
}

MixerPanel::~MixerPanel() = default;

void MixerPanel::setFourDecks (bool four)
{
    fourDecks = four;
    for (int d = 0; d < numDecks; ++d)
        strips[(size_t) d]->setVisible (d < 2 || four);
    resized();
}

void MixerPanel::resized()
{
    auto area = getLocalBounds().reduced (6);
    area.removeFromTop (16);
    crossfader.setBounds (area.removeFromBottom (28).reduced (juce::jmax (0, area.getWidth() / 8), 0));
    area.removeFromBottom (4);

    auto masterColumn = area.withSizeKeepingCentre (84, area.getHeight());
    auto left = area.withRight (masterColumn.getX()), right = area.withLeft (masterColumn.getRight());

    // Kanäle in Deck-Anordnung: C A | Master | B D
    if (fourDecks)
    {
        strips[2]->setBounds (left.removeFromLeft (left.getWidth() / 2));
        strips[3]->setBounds (right.removeFromRight (right.getWidth() / 2));
    }
    strips[0]->setBounds (left);
    strips[1]->setBounds (right);

    masterColumn.removeFromTop (6);
    auto meters = masterColumn.withTrimmedBottom (28);
    masterLeft.setBounds (meters.removeFromLeft (8).withTrimmedLeft (3));
    masterRight.setBounds (meters.removeFromRight (8).withTrimmedRight (3));
    masterColumn.reduce (10, 0);
    limiter.setBounds (masterColumn.removeFromBottom (24));
    const int h = juce::jmin (78, masterColumn.getHeight() / 5);
    for (auto* knob : { &master, &booth, &phones, &cueMix, &curve })
        knob->setBounds (masterColumn.removeFromTop (h).reduced (0, 2));
}

void MixerPanel::paint (juce::Graphics& g) { drawPanel (g, getLocalBounds(), external ? "MIXER  -  EXTERNAL: Fader und Summe am Hardware-Mixer" : "MIXER"); }

void MixerPanel::updateMeters()
{
    if (const bool now = engine.external.load(); now != external)
    {
        external = now;
        for (auto& s : strips)
            s->setExternal (now);
        for (auto* child : std::initializer_list<juce::Component*> { &master, &booth, &phones, &cueMix, &curve, &crossfader, &limiter })
            child->setEnabled (! now);
        repaint();
    }
    for (size_t c = 0; c < engine.channels.size(); ++c)
    {
        const float peak = engine.channels[c]->meter.take();
        strips[c]->meter.push (peak, peak > 1.0f);
    }
    const bool clip = engine.clipped.exchange (false);
    masterLeft.push (engine.masterL.take(), clip);
    masterRight.push (engine.masterR.take(), clip);
}
}
