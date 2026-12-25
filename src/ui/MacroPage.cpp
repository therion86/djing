#include "MacroPage.h"
#include "ControlMenu.h"

namespace dj
{
using namespace lightui;
using namespace light;

MacroPage::MacroPage (ControlRegistry& r, LightManager& m) : registry (r), light (m)
{
    setName ("Macros");
    list.setRowHeight (24);
    steps.setRowHeight (26);
    prepare (name, "Name", 40);
    name.onReturnKey = [this] { if (const auto t = name.getText().trim(); t.isNotEmpty() && t != shown.name && ! shown.isEmpty()) change ([&t] (Macro& x) { x.name = t; }, steps.getSelectedRow()); };
    name.onFocusLost = name.onReturnKey;
    prepare (wait, "0", 6, "0123456789,.");
    wait.setTooltip (T8 ("Sekunden bis zum nächsten Schritt. Leer = sofort, sonst mindestens 0,2."));
    wait.onReturnKey = [this]
    {
        const int i = steps.getSelectedRow();
        const double v = tidyWait (wait.getText().replaceCharacter (',', '.').getDoubleValue());
        if (juce::isPositiveAndBelow (i, (int) shown.steps.size()) && ! juce::exactlyEqual (v, shown.steps[(size_t) i].wait)) change ([i, v] (Macro& x) { x.steps[(size_t) i].wait = v; }, i);
        else showStep();
    };
    wait.onFocusLost = wait.onReturnKey;
    state.addItemList ({ "aus", "ein", "umschalten" }, 1);
    state.onChange = [this] { if (const int i = steps.getSelectedRow(); ! filling && i >= 0) change ([this, i] (Macro& x) { x.steps[(size_t) i].value = state.getSelectedId() - 1; }, i); };
    value.setSliderStyle (juce::Slider::LinearHorizontal);
    value.setTextBoxStyle (juce::Slider::TextBoxRight, false, 64, 22);
    value.setColour (juce::Slider::thumbColourId, colours::accent);
    const auto storeValue = [this] { if (const int i = steps.getSelectedRow(); ! filling && i >= 0 && ! value.isMouseButtonDown()) change ([this, i] (Macro& x) { x.steps[(size_t) i].value = value.getValue(); }, i); };
    value.onValueChange = storeValue;
    value.onDragEnd = [this] { if (const int i = steps.getSelectedRow(); i >= 0) change ([this, i] (Macro& x) { x.steps[(size_t) i].value = value.getValue(); }, i); };
    add.onClick = [this] { controlMenu (registry, light, true, [safe = SafePointer<MacroPage> (this)] (const juce::String& id) { if (safe != nullptr) safe->addStep (id); }).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (add)); };
    const auto move = [this] (int by)
    {
        const int i = steps.getSelectedRow();
        if (i >= 0 && juce::isPositiveAndBelow (i + by, (int) shown.steps.size())) change ([i, by] (Macro& x) { std::swap (x.steps[(size_t) i], x.steps[(size_t) (i + by)]); }, i + by);
    };
    up.onClick = [move] { move (-1); };
    down.onClick = [move] { move (1); };
    remove.onClick = [this] { if (const int i = steps.getSelectedRow(); i >= 0) change ([i] (Macro& x) { x.steps.erase (x.steps.begin() + i); }, juce::jmin (i, (int) shown.steps.size() - 2)); };
    erase.onClick = [this] { question = ask (*this, "Macro leeren", shown.name + T8 (" löschen? Tasten auf Layouts, die es starten, bleiben leer."), T8 ("Löschen"), [this, i = index] { light.setMacro (i, {}); show (i); }); };
    captions = { { &name, "Name" }, { &value, "Wert" }, { &wait, "Pause danach (s)" } };
    for (auto* c : std::initializer_list<juce::Component*> { &list, &steps, &name, &wait, &add, &up, &down, &remove, &erase }) addAndMakeVisible (c);
    addChildComponent (state);
    addChildComponent (value);
    light.addChangeListener (this);
    show (0);
}

MacroPage::~MacroPage()
{
    for (auto* e : { &name, &wait }) e->onFocusLost = nullptr;
    light.removeChangeListener (this);
}

void MacroPage::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (start->getToggleState() != light.isMacroRunning (index))
    {
        start->setLit (light.isMacroRunning (index));
        start->setButtonText (light.isMacroRunning (index) ? "ABBRECHEN" : "START");
        list.repaint();
    }
    if (! (light.getMacro (index) == shown)) show (index);
}

void MacroPage::show (int i)
{
    if (i != index)                             // angefangene Eingaben gehören noch zum bisherigen Macro
    {
        if (wait.hasKeyboardFocus (true)) wait.onReturnKey();
        if (name.hasKeyboardFocus (true)) name.onReturnKey();
    }
    index = i;
    shown = light.getMacro (i);
    start = std::make_unique<BoundButton> (registry, lightSlotId ("macro", i), "START", colours::accent);
    start->setLit (light.isMacroRunning (i));
    if (light.isMacroRunning (i)) start->setButtonText ("ABBRECHEN");
    addAndMakeVisible (*start);
    list.selectRow (i);
    list.repaint();
    {
        const juce::ScopedValueSetter<bool> guard (filling, true);
        steps.updateContent();
        steps.selectRow (shown.isEmpty() ? -1 : juce::jlimit (0, (int) shown.steps.size() - 1, steps.getSelectedRow()));
        if (shown.isEmpty()) steps.deselectAllRows();
    }
    name.setText (shown.name, false);
    resized();
    showStep();
}

void MacroPage::change (const std::function<void (Macro&)>& action, int select)
{
    auto m = light.getMacro (index);
    action (m);
    light.setMacro (index, std::move (m));
    shown = light.getMacro (index);
    {
        const juce::ScopedValueSetter<bool> guard (filling, true);
        steps.updateContent();
        if (juce::isPositiveAndBelow (select, (int) shown.steps.size())) steps.selectRow (select);
        else steps.deselectAllRows();
    }
    if (! name.hasKeyboardFocus (true)) name.setText (shown.name, false);
    list.repaint();
    showStep();
}

void MacroPage::addStep (const juce::String& id)
{
    if (! isMacroControl (id) || registry.find (id) == nullptr || (int) shown.steps.size() >= maxMacroSteps) return;
    const auto& c = registry.get (id);
    const int at = steps.getSelectedRow() >= 0 ? steps.getSelectedRow() + 1 : (int) shown.steps.size();
    change ([&] (Macro& m) { m.steps.insert (m.steps.begin() + at, { id, c.spec.kind == ControlKind::trigger || c.spec.kind == ControlKind::toggle ? 1.0 : c.get(), 0.0 }); }, at);
}

juce::String MacroPage::valueText (const MacroStep& s) const
{
    const auto& spec = registry.get (s.control).spec;
    if (spec.kind == ControlKind::trigger) return {};
    if (spec.kind == ControlKind::toggle) return s.value > 1.5 ? "umschalten" : s.value > 0.5 ? "ein" : "aus";
    if (s.control == "light.speed") return juce::StringArray { T8 ("× ¼"), T8 ("× ½"), T8 ("× 1"), T8 ("× 2"), T8 ("× 4") }[juce::roundToInt (s.value)];
    if (juce::exactlyEqual (spec.min, 0.0) && juce::exactlyEqual (spec.max, 1.0)) return juce::String (juce::roundToInt (s.value * 100.0)) + " %";
    return spec.kind == ControlKind::stepped ? juce::String (juce::roundToInt (s.value)) : juce::String (s.value, 1).replaceCharacter ('.', ',');
}

void MacroPage::showStep()
{
    const juce::ScopedValueSetter<bool> guard (filling, true);
    const int i = steps.getSelectedRow();
    const auto* s = juce::isPositiveAndBelow (i, (int) shown.steps.size()) ? &shown.steps[(size_t) i] : nullptr;
    const auto kind = s != nullptr ? registry.get (s->control).spec.kind : ControlKind::trigger;
    state.setVisible (kind == ControlKind::toggle);
    value.setVisible (kind == ControlKind::continuous || kind == ControlKind::stepped);
    if (state.isVisible()) state.setSelectedId (juce::roundToInt (s->value) + 1, juce::dontSendNotification);
    if (value.isVisible())
    {
        const auto& spec = registry.get (s->control).spec;
        const bool percent = juce::exactlyEqual (spec.min, 0.0) && juce::exactlyEqual (spec.max, 1.0) && kind == ControlKind::continuous;
        value.setRange (spec.min, spec.max, kind == ControlKind::stepped ? 1.0 : 0.0);
        value.textFromValueFunction = [percent, kind] (double v) { return percent ? juce::String (juce::roundToInt (v * 100.0)) + " %" : juce::String (v, kind == ControlKind::stepped ? 0 : 1).replaceCharacter ('.', ','); };
        value.valueFromTextFunction = [percent] (const juce::String& t) { const double v = t.replaceCharacter (',', '.').getDoubleValue(); return percent ? v / 100.0 : v; };
        value.setValue (s->value, juce::dontSendNotification);
        value.updateText();
    }
    wait.setText (s != nullptr && s->wait > 0.0 ? juce::String (s->wait, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".").replaceCharacter ('.', ',') : juce::String(), false);
    wait.setEnabled (s != nullptr);
    up.setEnabled (s != nullptr && i > 0);
    down.setEnabled (s != nullptr && i + 1 < (int) shown.steps.size());
    remove.setEnabled (s != nullptr);
    add.setEnabled ((int) shown.steps.size() < maxMacroSteps);
    name.setEnabled (! shown.isEmpty());
    erase.setEnabled (! shown.isEmpty());
    start->setEnabled (! shown.isEmpty());
    steps.repaint();
    repaint();
}

void MacroPage::Pool::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    const auto& m = page.light.getMacro (row);
    if (selected) g.fillAll (colours::accent.withAlpha (0.3f));
    g.setFont (uiFont (13.0f));
    g.setColour (colours::dimText);
    g.drawText (juce::String (row + 1), 4, 0, 22, h, juce::Justification::centredRight);
    g.setColour (m.isEmpty() ? colours::dimText : page.light.isMacroRunning (row) ? colours::accent : colours::text);
    g.drawText (m.isEmpty() ? juce::String ("leer") : m.name, 32, 0, w - 36, h, juce::Justification::centredLeft, true);
}

void MacroPage::Steps::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (! juce::isPositiveAndBelow (row, getNumRows())) return;
    const auto& s = page.shown.steps[(size_t) row];
    g.fillAll (selected ? colours::accent.withAlpha (0.3f) : row % 2 != 0 ? colours::panel : colours::sunken);
    g.setFont (uiFont (14.0f));
    g.setColour (colours::dimText);
    g.drawText (juce::String (row + 1), 4, 0, 26, h, juce::Justification::centredRight);
    if (s.wait > 0.0) g.drawText ("dann " + juce::String (s.wait, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".").replaceCharacter ('.', ',') + " s Pause", w - 150, 0, 142, h, juce::Justification::centredRight);
    g.setColour (colours::text);
    g.drawText (controlSentence (page.registry, page.light, s.control), 40, 0, w - 310, h, juce::Justification::centredLeft, true);
    g.setColour (colours::accent);
    g.drawText (page.valueText (s), w - 262, 0, 104, h, juce::Justification::centredLeft, true);
}

void MacroPage::resized()
{
    auto area = getLocalBounds().reduced (10);
    list.setBounds (area.removeFromLeft (190));
    area.removeFromLeft (14);
    auto r = area.removeFromTop (rowHeight + 4);
    if (start != nullptr) start->setBounds (r.removeFromLeft (130));
    r.removeFromLeft (70);
    name.setBounds (r.removeFromLeft (240).reduced (0, 2));
    erase.setBounds (r.removeFromRight (110).reduced (0, 2));
    area.removeFromTop (12);
    stepTitle = area.removeFromTop (20);
    hint = area.removeFromBottom (36);
    area.removeFromBottom (gap);
    r = area.removeFromBottom (rowHeight);
    r.removeFromLeft (46);
    value.setBounds (r.removeFromLeft (260));
    state.setBounds (value.getBounds().withWidth (130));
    r.removeFromLeft (130);
    wait.setBounds (r.removeFromLeft (60));
    area.removeFromBottom (gap);
    r = area.removeFromBottom (rowHeight);
    for (auto [c, w] : { std::pair<juce::Component*, int> { &add, 110 }, { &up, 70 }, { &down, 70 }, { &remove, 80 } }) { c->setBounds (r.removeFromLeft (w)); r.removeFromLeft (gap); }
    area.removeFromBottom (gap);
    steps.setBounds (area);
}

void MacroPage::paint (juce::Graphics& g)
{
    g.setColour (colours::text);
    g.setFont (uiFont (13.0f, true));
    g.drawText ("SCHRITTE", stepTitle, juce::Justification::centredLeft);
    g.setFont (uiFont (13.0f));
    g.setColour (colours::dimText);
    for (auto& [c, text] : captions)
        if (c != &value || value.isVisible() || state.isVisible()) g.drawText (T8 (text), c->getX() - 126, c->getY(), 120, c->getHeight(), juce::Justification::centredRight, true);
    g.drawFittedText (T8 ("Die Schritte laufen von oben nach unten, genau wie von Hand gedrückt. Beispiel: Gruppe wählen, Preset, Effekt. Ein zweiter Druck auf START bricht ein wartendes Macro ab."), hint, juce::Justification::topLeft, 2);
}
}
