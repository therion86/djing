#include "LightShowPage.h"

namespace dj
{
using namespace lightui;
namespace
{
juce::String number (double v) { return juce::String (v, 2).trimCharactersAtEnd ("0").trimCharactersAtEnd (".").replaceCharacter ('.', ','); }
double parse (const juce::TextEditor& e) { return e.getText().replaceCharacter (',', '.').getDoubleValue(); }
constexpr const char* numeric = "0123456789,.";
}

/** Platz einer Gruppe, eines Presets oder Phasers. Klick ruft ab oder belegt, wenn SPEICHERN leuchtet. */
struct LightShowPage::Tile : BoundButton
{
    static const char* idOf (Pool p) { return p == Pool::group ? "group" : p == Pool::preset ? "preset" : "phaser"; }
    Tile (ControlRegistry& r, LightManager& m, Pool p, int i) : BoundButton (r, lightSlotId (idOf (p), i), {}, colours::accent), light (m), registry (r), pool (p), index (i) {}
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (pool == Pool::group && e.mods.isCtrlDown() && ! e.mods.isPopupMenu() && registry.getLearnMode() == nullptr) light.selectGroup (index, true);
        else BoundButton::mouseDown (e);
    }
    void refresh()
    {
        juce::String now;
        std::optional<juce::Colour> c;
        bool lit = false;
        if (pool == Pool::group)
        {
            const auto& g = light.getGroup (index);
            now = g.name;
            used = ! g.ids.empty();
            lit = used && std::all_of (g.ids.begin(), g.ids.end(), [this] (int id) { return light.isSelected (id); });
        }
        else if (pool == Pool::phaser)
        {
            const auto& p = light.getPhaser (index);
            now = p.name;
            used = ! p.isEmpty();
            lit = used && light.isPhaserOn (index);
        }
        else
        {
            const auto& p = light.getPreset (index);
            now = p.name;
            used = ! p.isEmpty();
            if (used) c = light.getColour (p);
        }
        const bool store = registry.get ("light.store").isOn();
        if (now == text && c == swatch && lit == selected && store == storing && used == wasUsed) return;
        text = now;
        swatch = c;
        selected = lit;
        storing = store;
        wasUsed = used;
        setName (text);
        repaint();
    }
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (down ? colours::outline : ! used ? colours::sunken : over ? colours::raised.brighter (0.1f) : colours::raised);
        g.fillRoundedRectangle (area, 3.0f);
        if (swatch)
        {
            g.setColour (*swatch);
            g.fillRoundedRectangle (area.withTrimmedTop (area.getHeight() - 6.0f), 2.0f);
        }
        g.setColour (storing ? colours::warning : selected ? colours::accent : colours::outline);
        g.drawRoundedRectangle (area, 3.0f, storing || selected ? 1.6f : 1.0f);
        g.setColour (used ? colours::text : colours::dimText.withAlpha (0.6f));
        g.setFont (uiFont (12.0f));
        g.drawFittedText (used ? text : juce::String (index + 1), getLocalBounds().reduced (4, 2).withTrimmedBottom (swatch ? 6 : 0), juce::Justification::centred, 2, 0.75f);
        if (const auto learn = registry.getLearnMode()) drawLearnFrame (g, getLocalBounds(), learn->state (registry.get (lightSlotId (idOf (pool), index))));
    }
    LightManager& light;
    ControlRegistry& registry;
    const Pool pool;
    const int index;
    juce::String text;
    std::optional<juce::Colour> swatch;
    bool used = false, wasUsed = false, selected = false, storing = false;
};

struct LightShowPage::Strip : juce::Component
{
    Strip (ControlRegistry& r, LightManager& m, int i)
        : light (m), registry (r), index (i), go (r, executorId (i, "go"), "GO", colours::accent), back (r, executorId (i, "back"), T8 ("ZURÜCK"), colours::accent), off (r, executorId (i, "off"), "AUS", colours::accent),
          flash (r, executorId (i, "flash"), "FLASH", colours::warning), fader (r, executorId (i, "fader"), {}, colours::accent, BoundSlider::Style::vertical)
    {
        for (auto* c : std::initializer_list<juce::Component*> { &go, &back, &off, &flash, &fader }) addAndMakeVisible (c);
    }
    void refresh (bool isShown)
    {
        shown = isShown;
        const auto& e = light.getExecutor (index);
        setName (juce::String (index + 1) + "  " + (e.cues.empty() ? juce::String ("leer") : e.name));
        go.setButtonText (registry.get ("light.store").isOn() ? "+ CUE" : "GO");
        repaint();
    }
    void mouseDown (const juce::MouseEvent&) override { if (onSelect) onSelect(); }
    void resized() override
    {
        auto area = getLocalBounds().reduced (6);
        area.removeFromTop (54);
        fader.setBounds (area.removeFromLeft (30));
        area.removeFromLeft (4);
        const int h = (area.getHeight() - 9) / 5;
        go.setBounds (area.removeFromTop (2 * h)); area.removeFromTop (3);
        flash.setBounds (area.removeFromTop (h)); area.removeFromTop (3);
        back.setBounds (area.removeFromTop (h)); area.removeFromTop (3);
        off.setBounds (area);
    }
    void paint (juce::Graphics& g) override
    {
        const auto& e = light.getExecutor (index);
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        g.setColour (colours::sunken);
        g.fillRoundedRectangle (area, 4.0f);
        g.setColour (shown ? colours::accent : colours::outline);
        g.drawRoundedRectangle (area, 4.0f, shown ? 1.6f : 1.0f);
        auto text = getLocalBounds().reduced (7, 5);
        const auto line = [&] (const juce::String& s, juce::Colour c, bool bold)
        {
            g.setColour (c);
            g.setFont (uiFont (12.0f, bold));
            g.drawText (s, text.removeFromTop (16), juce::Justification::centredLeft, true);
        };
        const auto name = [&e] (int i) { return juce::String (i + 1) + "  " + e.cues[(size_t) i].name; };
        const int count = (int) e.cues.size();
        line (getName(), count == 0 ? colours::dimText : colours::text, true);
        if (count == 0) return;
        line (e.current >= 0 ? name (e.current) : juce::String (count) + (count == 1 ? " Cue, aus" : " Cues, aus"), e.current >= 0 ? colours::accent : colours::dimText, false);
        const int next = e.current + 1 < count ? e.current + 1 : e.loop ? 0 : -1;
        if (next >= 0 && next != e.current) line ("dann " + name (next), colours::dimText, false);
    }
    std::function<void()> onSelect;
    LightManager& light;
    ControlRegistry& registry;
    const int index;
    BoundButton go, back, off, flash;
    BoundSlider fader;
    bool shown = false;
};

//==============================================================================
LightShowPage::LightShowPage (ControlRegistry& r, LightManager& m) : registry (r), light (m)
{
    setName ("Show");
    for (int i = 0; i < numLightGroups; ++i)
    {
        addAndMakeVisible (*groups.emplace_back (std::make_unique<Tile> (r, m, Pool::group, i)));
        groups.back()->onRightClick = [this, i] { openMenu (Pool::group, i); };
    }
    for (int i = 0; i < numLightPresets; ++i)
    {
        addAndMakeVisible (*presets.emplace_back (std::make_unique<Tile> (r, m, Pool::preset, i)));
        presets.back()->onRightClick = [this, i] { openMenu (Pool::preset, i); };
    }
    for (int i = 0; i < numLightPhasers; ++i)
    {
        addAndMakeVisible (*phasers.emplace_back (std::make_unique<Tile> (r, m, Pool::phaser, i)));
        phasers.back()->onRightClick = [this, i] { openMenu (Pool::phaser, i); };
    }
    for (int i = 0; i < numLightExecutors; ++i)
    {
        addAndMakeVisible (*strips.emplace_back (std::make_unique<Strip> (r, m, i)));
        strips.back()->onSelect = [this, i] { showExecutor (i); };
    }
    auto& h = cues.getHeader();
    const auto fixed = juce::TableHeaderComponent::visible | juce::TableHeaderComponent::resizable;
    h.addColumn ("Nr.", 1, 40, 30, 60, fixed);
    h.addColumn ("Name", 2, 200, 60, -1, fixed);
    h.addColumn ("Fade", 3, 60, 40, 90, fixed);
    h.addColumn ("Weiter", 4, 80, 50, 120, fixed);
    h.addColumn ("Lampen", 5, 60, 40, 90, fixed);
    h.setStretchToFitActive (true);
    cues.setModel (this);
    cues.setRowHeight (24);

    prepare (executorName, "Name", 40);
    prepare (cueName, "Name", 40);
    prepare (offFade, "0", 6, numeric);
    prepare (fade, "0", 6, numeric);
    prepare (follow, "Go", 6, numeric);
    follow.setTooltip (T8 ("Sekunden nach dem Fade bis zum nächsten Cue. Leer = wartet auf GO."));
    for (auto* e : { &executorName, &offFade }) { e->onReturnKey = [this] { storeExecutor(); }; e->onFocusLost = e->onReturnKey; }
    for (auto* e : { &cueName, &fade, &follow }) { e->onReturnKey = [this] { storeCue(); }; e->onFocusLost = e->onReturnKey; }
    loop.onClick = [this] { storeExecutor(); };
    loop.setTooltip (T8 ("Nach dem letzten Cue geht es mit dem ersten weiter"));
    replace.setTooltip ("Ersetzt den Inhalt des Cues durch die aktuellen Handwerte");
    merge.setTooltip (T8 ("Fügt dem Cue die aktuellen Handwerte hinzu"));
    load.setTooltip ("Holt den Stand dieses Cues als Handwerte, zum Bearbeiten");
    replace.onClick = [this] { report (light.updateCue (executor, selectedCue(), true)); };
    merge.onClick = [this] { report (light.updateCue (executor, selectedCue(), false)); };
    load.onClick = [this] { light.loadCue (executor, selectedCue()); };
    up.onClick = [this] { const int i = selectedCue(); light.moveCue (executor, i, -1); if (i > 0) cues.selectRow (i - 1); };
    down.onClick = [this] { const int i = selectedCue(); light.moveCue (executor, i, 1); if (i + 1 < getNumRows()) cues.selectRow (i + 1); };
    remove.onClick = [this]
    {
        const int i = selectedCue();
        if (i < 0) return;
        question = ask (*this, T8 ("Cue löschen"), light.getExecutor (executor).cues[(size_t) i].name + T8 (" löschen? Spätere Cues verlieren die Werte, die sie von ihm übernehmen."), T8 ("Löschen"), [this, i, e = executor] { light.removeCue (e, i); });
    };
    clearExecutor.onClick = [this]
    {
        question = ask (*this, "Abspieler leeren", light.getExecutor (executor).name + T8 (" mit allen Cues löschen?"), T8 ("Löschen"), [this, e = executor] { light.clearExecutor (e); });
    };
    prepareHint (message);
    for (auto* c : std::initializer_list<juce::Component*> { &cues, &executorName, &offFade, &loop, &cueName, &fade, &follow, &replace, &merge, &load, &up, &down, &remove, &clearExecutor, &message }) addAndMakeVisible (c);
    storing = r.subscribe ("light.store", [this] (double) { refresh(); });
    light.addChangeListener (this);
    showExecutor (0);
}

LightShowPage::~LightShowPage()
{
    for (auto* e : { &executorName, &offFade, &cueName, &fade, &follow }) e->onFocusLost = nullptr;
    light.removeChangeListener (this);
}

int LightShowPage::getNumRows() { return (int) light.getExecutor (executor).cues.size(); }
int LightShowPage::selectedCue() const
{
    const int i = cues.getSelectedRow();
    return i < (int) light.getExecutor (executor).cues.size() ? i : -1;
}
void LightShowPage::report (const juce::Result& r) { message.setText (r.getErrorMessage(), juce::dontSendNotification); }

void LightShowPage::showExecutor (int i)
{
    // Angefangene Eingaben gehören noch zum bisherigen Executor.
    storeCue();
    storeExecutor();
    executor = i;
    executorName.setText (light.getExecutor (i).name, false);
    offFade.setText (number (light.getExecutor (i).offFade), false);
    cues.deselectAllRows();
    cues.updateContent();
    message.setText ({}, juce::dontSendNotification);
    refresh();
    if (getNumRows() > 0) cues.selectRow (juce::jmax (0, light.getExecutor (i).current));
    showCue (true);
}

/** force: Ein anderer Cue ist gewählt, das Feld mit dem Cursor muss auch wechseln. */
void LightShowPage::showCue (bool force)
{
    const auto& e = light.getExecutor (executor);
    const int i = selectedCue();
    const bool on = i >= 0;
    if (force || ! cueName.hasKeyboardFocus (true)) cueName.setText (on ? e.cues[(size_t) i].name : juce::String(), false);
    if (force || ! fade.hasKeyboardFocus (true))    fade.setText (on ? number (e.cues[(size_t) i].fade) : juce::String(), false);
    if (force || ! follow.hasKeyboardFocus (true))  follow.setText (on && e.cues[(size_t) i].follow >= 0.0 ? number (e.cues[(size_t) i].follow) : juce::String(), false);
    for (auto* c : std::initializer_list<juce::Component*> { &cueName, &fade, &follow, &replace, &merge, &load, &remove }) c->setEnabled (on);
    up.setEnabled (i > 0);
    down.setEnabled (on && i + 1 < (int) e.cues.size());
}

void LightShowPage::refresh()
{
    for (auto& t : groups) t->refresh();
    for (auto& t : presets) t->refresh();
    for (auto& t : phasers) t->refresh();
    for (int i = 0; i < (int) strips.size(); ++i) strips[(size_t) i]->refresh (i == executor);
    const auto& e = light.getExecutor (executor);
    const bool used = ! e.cues.empty();
    if (! executorName.hasKeyboardFocus (true)) executorName.setText (e.name, false);
    if (! offFade.hasKeyboardFocus (true))      offFade.setText (used ? number (e.offFade) : juce::String(), false);
    loop.setToggleState (used && e.loop, juce::dontSendNotification);
    for (auto* c : std::initializer_list<juce::Component*> { &executorName, &offFade, &loop, &clearExecutor }) c->setEnabled (used);
    cues.updateContent();
    cues.repaint();
    showCue();
    repaint (cueTitle);
}

void LightShowPage::storeCue()
{
    const int i = selectedCue();
    if (i < 0) return;
    const auto& c = light.getExecutor (executor).cues[(size_t) i];
    const double newFade = parse (fade), newFollow = follow.getText().trim().isEmpty() ? -1.0 : parse (follow);
    if (cueName.getText() == c.name && fade.getText() == number (c.fade) && follow.getText() == (c.follow >= 0.0 ? number (c.follow) : juce::String())) return;
    report (light.editCue (executor, i, cueName.getText(), newFade, newFollow));
}

void LightShowPage::storeExecutor()
{
    const auto& e = light.getExecutor (executor);
    if (e.cues.empty() || (executorName.getText() == e.name && offFade.getText() == number (e.offFade) && loop.getToggleState() == e.loop)) return;
    light.editExecutor (executor, executorName.getText(), parse (offFade), loop.getToggleState());
}

void LightShowPage::rename (const juce::String& old, std::function<void (const juce::String&)> done)
{
    nameWindow = std::make_unique<juce::AlertWindow> ("Umbenennen", juce::String(), juce::MessageBoxIconType::NoIcon, this);
    nameWindow->addTextEditor ("name", old);
    nameWindow->addButton (T8 ("Übernehmen"), 1, juce::KeyPress (juce::KeyPress::returnKey));
    nameWindow->addButton ("Abbrechen", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    nameWindow->enterModalState (true, juce::ModalCallbackFunction::create ([safe = SafePointer<LightShowPage> (this), done] (int result)
    {
        if (safe == nullptr || safe->nameWindow == nullptr) return;
        const auto text = safe->nameWindow->getTextEditorContents ("name");
        safe->nameWindow->setVisible (false);
        if (result == 1) done (text);
    }));
}

void LightShowPage::openMenu (Pool pool, int i)
{
    if (pool == Pool::phaser)
    {
        juce::PopupMenu m;
        m.addItem ("Bearbeiten ...", [this, i] { if (onEditPhaser) onEditPhaser (i); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (phasers[(size_t) i].get()).withDeletionCheck (*this));
        return;
    }
    const bool group = pool == Pool::group;
    const bool used = group ? ! light.getGroup (i).ids.empty() : ! light.getPreset (i).isEmpty();
    const auto name = group ? light.getGroup (i).name : light.getPreset (i).name;
    juce::PopupMenu menu;
    menu.addItem ("Umbenennen ...", used, false, [this, group, i, name] { rename (name, [this, group, i] (const juce::String& n) { if (group) light.renameGroup (i, n); else light.renamePreset (i, n); }); });
    if (group) menu.addItem (T8 ("Zur Auswahl hinzufügen"), used, false, [this, i] { light.selectGroup (i, true); });
    menu.addItem (T8 ("Löschen ..."), used, false, [this, group, i, name]
    {
        question = ask (*this, T8 ("Löschen"), name + (group ? T8 (" löschen? Die Lampen selbst bleiben.") : T8 (" löschen? Cues behalten ihre Werte.")), T8 ("Löschen"), [this, group, i] { if (group) light.clearGroup (i); else light.clearPreset (i); });
    });
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (group ? groups[(size_t) i].get() : presets[(size_t) i].get()).withDeletionCheck (*this));
}

//==============================================================================
void LightShowPage::paintRowBackground (juce::Graphics& g, int row, int, int, bool selected)
{
    g.fillAll (selected ? colours::accent.withAlpha (0.3f) : row % 2 != 0 ? colours::panel : colours::sunken);
}

void LightShowPage::paintCell (juce::Graphics& g, int row, int column, int w, int h, bool)
{
    const auto& e = light.getExecutor (executor);
    if (! juce::isPositiveAndBelow (row, (int) e.cues.size())) return;
    const auto& c = e.cues[(size_t) row];
    const auto text = column == 1 ? juce::String (row + 1) : column == 2 ? c.name : column == 3 ? number (c.fade) + " s"
                    : column == 4 ? (c.follow < 0.0 ? juce::String ("Go") : "nach " + number (c.follow) + " s") : juce::String (c.look.size());
    g.setColour (row == e.current ? colours::accent : column == 2 ? colours::text : colours::dimText);
    g.setFont (uiFont (13.0f, row == e.current));
    g.drawText (text, 5, 0, w - 8, h, juce::Justification::centredLeft, true);
}

void LightShowPage::resized()
{
    auto area = getLocalBounds().reduced (10);
    auto bottom = area.removeFromBottom (juce::jlimit (196, 260, area.getHeight() * 36 / 100));
    area.removeFromBottom (gap);
    const int columns = (int) strips.size();
    for (int i = 0; i < columns; ++i)
    {
        const int x = bottom.getX() + i * (bottom.getWidth() + gap) / columns, end = bottom.getX() + (i + 1) * (bottom.getWidth() + gap) / columns - gap;
        strips[(size_t) i]->setBounds (x, bottom.getY(), end - x, bottom.getHeight());
    }
    auto left = area.removeFromLeft (area.getWidth() * 54 / 100);
    area.removeFromLeft (14);

    const int cell = (left.getHeight() - 3 * 18) / 9;
    const auto grid = [&left, cell] (std::vector<std::unique_ptr<Tile>>& tiles)
    {
        for (size_t start = 0; start < tiles.size(); start += 8)
        {
            const auto line = left.removeFromTop (cell);
            for (int x = 0; x < 8; ++x)
                tiles[start + (size_t) x]->setBounds (juce::Rectangle<int>::leftTopRightBottom (line.getX() + x * line.getWidth() / 8, line.getY(), line.getX() + (x + 1) * line.getWidth() / 8, line.getBottom()).reduced (2));
        }
    };
    groupTitle = left.removeFromTop (18);
    grid (groups);
    presetTitle = left.removeFromTop (18);
    grid (presets);
    phaserTitle = left.removeFromTop (18);
    grid (phasers);

    cueTitle = area.removeFromTop (20);
    executorLabels = area.removeFromTop (16);
    auto r = area.removeFromTop (rowHeight);
    clearExecutor.setBounds (r.removeFromRight (120)); r.removeFromRight (gap);
    loop.setBounds (r.removeFromRight (106)); r.removeFromRight (gap);
    offFade.setBounds (r.removeFromRight (70)); r.removeFromRight (gap);
    executorName.setBounds (r);
    area.removeFromTop (gap);
    message.setBounds (area.removeFromBottom (18));
    const std::array<juce::TextButton*, 6> buttons { &replace, &merge, &load, &up, &down, &remove };
    r = area.removeFromBottom (rowHeight);
    for (int i = 0; i < 6; ++i) buttons[(size_t) i]->setBounds (r.removeFromLeft ((r.getWidth() + gap) / (6 - i) - gap).withHeight (rowHeight)), r.removeFromLeft (gap);
    area.removeFromBottom (gap);
    r = area.removeFromBottom (rowHeight);
    follow.setBounds (r.removeFromRight (90)); r.removeFromRight (gap);
    fade.setBounds (r.removeFromRight (70)); r.removeFromRight (gap);
    cueName.setBounds (r);
    cueLabels = area.removeFromBottom (16);
    area.removeFromBottom (2);
    cues.setBounds (area);
}

void LightShowPage::paint (juce::Graphics& g)
{
    g.setColour (colours::text);
    g.setFont (uiFont (13.0f, true));
    g.drawText (T8 ("GRUPPEN"), groupTitle, juce::Justification::centredLeft);
    g.drawText (T8 ("PRESETS"), presetTitle, juce::Justification::centredLeft);
    g.drawText (T8 ("EFFEKTE"), phaserTitle, juce::Justification::centredLeft);
    const auto& e = light.getExecutor (executor);
    g.drawText (T8 ("CUELISTE: ") + (e.cues.empty() ? "Abspieler " + juce::String (executor + 1) + " (leer)" : e.name), cueTitle, juce::Justification::centredLeft, true);
    g.setColour (colours::dimText);
    g.setFont (uiFont (12.0f));
    g.drawText (T8 ("Klick ruft ab, Rechtsklick benennt um"), groupTitle, juce::Justification::centredRight, true);
    g.drawText (T8 ("Lampen wählen, Klick startet und stoppt, Rechtsklick bearbeitet"), phaserTitle, juce::Justification::centredRight, true);
    g.drawText (T8 ("Doppelklick springt zum Cue"), cueTitle, juce::Justification::centredRight, true);
    for (auto [c, text, row] : { std::tuple<juce::Component*, const char*, juce::Rectangle<int>*> { &executorName, "Name des Abspielers", &executorLabels }, { &offFade, "Aus in s", &executorLabels },
                                 { &cueName, "Name des Cues", &cueLabels }, { &fade, "Fade in s", &cueLabels }, { &follow, "Weiter nach s", &cueLabels } })
        g.drawText (text, c->getX() + 2, row->getY(), juce::jmax (90, c->getWidth()), 16, juce::Justification::centredLeft);
}
}
