#include "KeyboardPage.h"
#include "Theme.h"
#include "core/ControlCatalog.h"
#include "core/Text.h"

namespace dj
{
static const auto help = [] { return T8 ("Feld anklicken und Taste drücken. Rechtsklick leert das Feld, Esc bricht ab."); };

KeyboardPage::KeyboardPage (ControlRegistry& r, SettingsManager& s) : registry (r), keys (s), message (help())
{
    rows.push_back ({ "DECKS", {} });
    bool windows = false;
    for (auto& a : KeyMap::actions())
    {
        if (a.id.startsWith ("deck."))
        {
            if (a.id.startsWith ("deck.1.")) rows.push_back ({ registry.get (a.id).spec.name.fromFirstOccurrenceOf (": ", false, false), {} });
            rows.back().ids.add (a.id);
            continue;
        }
        if (! std::exchange (windows, true)) rows.push_back ({ "ANSICHT, VIDEO, LICHT", {} });
        rows.push_back ({ registry.get (a.id).spec.name, { a.id } });
    }
    list.setModel (this);
    list.setRowHeight (26);
    list.setWantsKeyboardFocus (false);
    reset.setWantsKeyboardFocus (false);
    reset.onClick = [this] { capturing.clear(); keys.resetAll(); show (T8 ("Alle Tasten stehen wieder auf Standard.")); };
    addAndMakeVisible (list);
    addAndMakeVisible (reset);
    setWantsKeyboardFocus (true);
}

void KeyboardPage::resized()
{
    auto area = getLocalBounds().reduced (8);
    reset.setBounds (area.removeFromBottom (28).removeFromRight (200));
    area.removeFromBottom (6);
    list.setBounds (area);
}

void KeyboardPage::paint (juce::Graphics& g)
{
    g.setColour (capturing.isNotEmpty() ? colours::warning : colours::dimText);
    g.setFont (uiFont (13.0f));
    g.drawFittedText (message, 18, reset.getY(), reset.getX() - 28, reset.getHeight(), juce::Justification::centredLeft, 2);
}

juce::Rectangle<int> KeyboardPage::cell (const Row& row, int index, int w, int h) const
{
    constexpr int cellWidth = 112;
    return juce::Rectangle<int> (w - 12 - cellWidth * (row.ids.size() > 1 ? numDecks - index : 1), 0, cellWidth, h).reduced (3, 2);
}

void KeyboardPage::paintListBoxItem (int index, juce::Graphics& g, int w, int h, bool)
{
    if (! juce::isPositiveAndBelow (index, getNumRows())) return;
    const auto& row = rows[(size_t) index];
    const bool title = row.ids.isEmpty();
    if (title)
    {
        g.setColour (colours::raised);
        g.fillRect (0, 0, w, h);
    }
    g.setColour (colours::text);
    g.setFont (uiFont (13.0f, title));
    g.drawText (row.name, 10, 0, w - 140, h, juce::Justification::centredLeft);
    if (title && index == 0)
        for (int d = 0; d < numDecks; ++d)
        {
            g.setColour (deckColour (d));
            g.drawText (deckLetter (d), cell (rows[1], d, w, h), juce::Justification::centred);
        }
    for (int i = 0; i < row.ids.size(); ++i)
    {
        const auto area = cell (row, i, w, h);
        const bool active = row.ids[i] == capturing;
        g.setColour (active ? colours::warning.withAlpha (0.25f) : colours::raised);
        g.fillRoundedRectangle (area.toFloat(), 3.0f);
        const auto text = KeyMap::describe (keys.get (row.ids[i]));
        g.setColour (active ? colours::warning : text.isEmpty() ? colours::dimText : keys.isChanged (row.ids[i]) ? colours::accent : colours::text);
        g.setFont (uiFont (13.0f, ! active && text.isNotEmpty()));
        g.drawFittedText (active ? T8 ("Taste ...") : text.isEmpty() ? T8 ("–") : text, area.reduced (4, 0), juce::Justification::centred, 1);
    }
}

void KeyboardPage::listBoxItemClicked (int index, const juce::MouseEvent& e)
{
    if (! juce::isPositiveAndBelow (index, getNumRows())) return;
    const auto& row = rows[(size_t) index];
    for (int i = 0; i < row.ids.size(); ++i)
        if (cell (row, i, e.eventComponent->getWidth(), list.getRowHeight()).contains (e.getPosition()))
        {
            if (! e.mods.isPopupMenu()) return capture (row.ids[i]);
            capturing.clear();
            keys.assign (row.ids[i], {});
            return show (nameOf (row.ids[i]) + T8 (" hat keine Taste mehr."));
        }
    stopCapture();
}

juce::String KeyboardPage::nameOf (const juce::String& id) const { return "\"" + registry.get (id).spec.name + "\""; }

void KeyboardPage::capture (const juce::String& id)
{
    grabKeyboardFocus();
    capturing = id;
    show (T8 ("Taste drücken für ") + nameOf (id) + ". Esc bricht ab.");
}

void KeyboardPage::stopCapture()
{
    if (capturing.isEmpty()) return;
    capturing.clear();
    show (help());
}

bool KeyboardPage::keyPressed (const juce::KeyPress& key)
{
    if (capturing.isEmpty()) return false;
    if (key == juce::KeyPress::escapeKey)
        stopCapture();
    else if (const auto reason = KeyMap::whyReserved (key); reason.isNotEmpty())
        show (reason + T8 (" Bitte eine andere Taste drücken."));
    else
    {
        const auto id = std::exchange (capturing, {});
        const auto previous = keys.assign (id, key);
        show (KeyMap::describe (key) + T8 (" gehört jetzt zu ") + nameOf (id) + (previous.isEmpty() ? juce::String (".") : ". " + nameOf (previous) + T8 (" hat dadurch keine Taste mehr.")));
    }
    return true;
}
}
