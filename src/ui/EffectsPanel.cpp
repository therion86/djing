#include "EffectsPanel.h"
#include "Theme.h"
#include "core/ControlCatalog.h"
#include "core/Musical.h"

namespace dj
{
struct EffectsPanel::Unit : juce::Component
{
    Unit (ControlRegistry& r, int unit)
        : index (unit), on (r, fxId (unit, "on"), "ON", colours::accent),
          mix (r, fxId (unit, "mix"), "D/W", colours::accent, BoundSlider::Style::knob)
    {
        for (int d = 0; d < numDecks; ++d)
            addAndMakeVisible (*assign.emplace_back (std::make_unique<BoundButton> (r, fxId (unit, "deck." + juce::String (d + 1)), deckLetter (d), deckColour (d))));
        for (int p = 1; p <= numFxParams; ++p)
            addAndMakeVisible (*params.emplace_back (std::make_unique<BoundSlider> (r, fxId (unit, "param." + juce::String (p)), "P" + juce::String (p), colours::accent, BoundSlider::Style::knob)));

        auto& control = r.get (fxId (unit, "type"));
        type.addItemList (effectNames(), 1);
        type.setSelectedId (juce::roundToInt (control.get()) + 1, juce::dontSendNotification);
        type.setTooltip (describeControl (control));
        type.setEnabled (control.isImplemented());
        type.onChange = [this, &control] { control.set (type.getSelectedId() - 1); };
        subscription = r.subscribe (fxId (unit, "type"), [this] (double v) { type.setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification); updateLabels(); });
        updateLabels();
        for (auto* child : std::initializer_list<juce::Component*> { &on, &mix, &type })
            addAndMakeVisible (child);
    }

    void updateLabels()
    {
        const auto names = effectParameterNames (type.getSelectedId() - 1);
        for (int p = 0; p < numFxParams; ++p)
            params[(size_t) p]->setLabel (names[p]);
    }

    void paint (juce::Graphics& g) override { drawPanel (g, getLocalBounds(), "FX " + juce::String (index + 1)); }

    void resized() override
    {
        auto area = getLocalBounds().reduced (6, 4);
        area.removeFromLeft (30);
        const int count = fourDecks ? 4 : 2;
        for (int d = 0; d < numDecks; ++d)
        {
            assign[(size_t) d]->setVisible (d < count);
            if (d < count)
                assign[(size_t) d]->setBounds (area.removeFromLeft (27).withSizeKeepingCentre (24, 26));
        }
        area.removeFromLeft (6);
        on.setBounds (area.removeFromRight (40).withSizeKeepingCentre (38, 26));
        const int knob = juce::jlimit (30, 56, area.getWidth() / 7);
        mix.setBounds (area.removeFromRight (knob));
        for (int p = numFxParams; --p >= 0;)
            params[(size_t) p]->setBounds (area.removeFromRight (knob));
        type.setBounds (area.withSizeKeepingCentre (juce::jmin (180, area.getWidth() - 6), 26));
    }

    const int index;
    bool fourDecks = false;
    std::vector<std::unique_ptr<BoundButton>> assign;
    std::vector<std::unique_ptr<BoundSlider>> params;
    BoundButton on;
    BoundSlider mix;
    juce::ComboBox type;
    ControlRegistry::Subscription subscription;
};

EffectsPanel::EffectsPanel (ControlRegistry& r)
{
    for (int u = 0; u < numFxUnits; ++u)
        addAndMakeVisible (*units.emplace_back (std::make_unique<Unit> (r, u)));
}

EffectsPanel::~EffectsPanel() = default;

void EffectsPanel::setFourDecks (bool four)
{
    for (auto& u : units)
    {
        u->fourDecks = four;
        u->resized();
    }
}

void EffectsPanel::paint (juce::Graphics&) {}

void EffectsPanel::resized()
{
    auto area = getLocalBounds();
    units[0]->setBounds (area.removeFromLeft (area.getWidth() / 2 - 2));
    units[1]->setBounds (area.withTrimmedLeft (4));
}
}
