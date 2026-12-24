#include "MappingEditor.h"
#include "Theme.h"

namespace dj
{
static constexpr int rowHeight = 24, rowGap = 4, nameWidth = 96, sideWidth = 330;

MappingEditor::MappingEditor (ControlRegistry& r, VideoManager& v)
    : registry (r), video (v), pattern (r, "video.testpattern", mapping::patternNames()), out (r, "video.output", "AUSGABE", juce::Colours::red.brighter (0.2f)), blackout (r, "video.blackout", "BLACKOUT", juce::Colours::red)
{
    for (auto* c : std::initializer_list<juce::Component*> { &canvas, &outputs, &monitor, &resolution, &hertz, &preset, &gridColumns, &gridRows, &turns, &maskMode, &addOutput, &removeOutput, &savePresetButton, &deletePresetButton, &more,
                                                             &undoButton, &cornersButton, &warpButton, &cropButton, &addSliceButton, &addMaskButton, &duplicateButton, &removeButton, &upButton, &downButton, &resetButton,
                                                             &enabled, &smooth, &flipX, &flipY, &pattern, &out, &blackout, &list })
        addAndMakeVisible (c);
    addOutput.setTooltip (T8 ("Weiteren Bildschirm oder Projektor hinzufügen"));
    removeOutput.setTooltip ("Diesen Ausgang entfernen");
    cornersButton.setTooltip (T8 ("Fläche verschieben und an den Ecken verzerren (Corner Pinning, Perspektive)"));
    warpButton.setTooltip (T8 ("Fläche über ein Gitter von Kontrollpunkten verformen"));
    cropButton.setTooltip (T8 ("Ausschnitt des Videobilds wählen, den die Fläche zeigt"));
    preset.setTextWhenNothingSelected ("Mapping-Preset");
    monitor.setTextWhenNothingSelected ("kein freier Bildschirm");

    outputs.onChange = [this] { if (! refreshing && outputs.getSelectedId() > 0) selectOutput (outputs.getSelectedId() - 1); };
    addOutput.onClick = [this]
    {
        edit ([] (Mapping& m) { if ((int) m.screens.size() < Mapping::maxScreens) m.screens.emplace_back(); });
        selectOutput ((int) video.getMapping().screens.size() - 1);
    };
    removeOutput.onClick = [this]
    {
        const int gone = output;
        selectOutput (juce::jmax (0, output - 1));
        edit ([gone] (Mapping& m) { if (m.screens.size() > 1) m.screens.erase (m.screens.begin() + gone); });
    };
    enabled.onClick = [this] { edit ([this] (Mapping& m) { m.screens[(size_t) output].enabled = enabled.getToggleState(); }); };
    monitor.onChange = [this]
    {
        const int i = monitor.getSelectedId() - 1;
        if (refreshing || i < 0 || i >= (int) monitors.size()) return;
        undoList.push_back (video.getMapping());
        video.setMonitor (monitors[(size_t) i].name, output);
    };
    resolution.onChange = [this]
    {
        if (refreshing) return;
        const int id = resolution.getSelectedId();
        edit ([&] (Mapping& m)
        {
            auto& mode = m.screens[(size_t) output].mode;
            mode = {};
            if (id > 1)
                for (auto& x : modes)               // sortiert: höchste Bildrate zuerst, nahe am bisherigen Wert bleiben
                    if (x.width == id >> 14 && x.height == (id & 16383) && (mode.isDefault() || x.hertz == MonitorInfo::currentMode (video.getMonitor (output)).hertz)) mode = x;
        });
    };
    hertz.onChange = [this] { if (! refreshing && hertz.getSelectedId() > 0) edit ([this] (Mapping& m) { m.screens[(size_t) output].mode.hertz = hertz.getSelectedId(); }); };

    preset.onChange = [this]
    {
        if (refreshing || preset.getSelectedId() < 1) return;
        undoList.push_back (video.getMapping());
        video.loadPreset (video.getPresetNames()[preset.getSelectedId() - 1]);
    };
    savePresetButton.onClick = [this] { askName ("Mapping-Preset speichern", video.getPreset(), [this] (const juce::String& n) { video.savePreset (n); }); };
    deletePresetButton.onClick = [this]
    {
        const auto name = video.getPreset();
        juce::PopupMenu m;
        m.addItem ("\"" + name + T8 ("\" endgültig löschen"), [safe = SafePointer<MappingEditor> (this), name] { if (safe != nullptr) safe->video.deletePreset (name); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (deletePresetButton));
    };
    more.onClick = [this] { showMenu(); };
    undoButton.onClick = [this] { undo(); };
    for (auto [b, t] : { std::pair { &cornersButton, Tool::corners }, { &warpButton, Tool::warp }, { &cropButton, Tool::crop } })
    {
        b->setColour (juce::TextButton::buttonOnColourId, colours::accent);
        b->onClick = [this, t] { setTool (t); };
    }
    addSliceButton.onClick = [this] { addSlice(); };
    addMaskButton.onClick = [this] { addMask(); };
    duplicateButton.onClick = [this] { duplicateItem(); };
    removeButton.onClick = [this] { removeItem(); };
    upButton.onClick = [this] { moveItem (1); };            // spätere Flächen liegen oben, die Liste zeigt sie unten
    downButton.onClick = [this] { moveItem (-1); };
    upButton.setTooltip (T8 ("Fläche vor die anderen legen"));
    downButton.setTooltip (T8 ("Fläche hinter die anderen legen"));
    resetButton.onClick = [this]
    {
        if (selectedMask() >= 0)
            return editMask ([] (MappingMask& m) { m = { m.name, true, false, 0.0f, { { 0.3f, 0.3f }, { 0.7f, 0.3f }, { 0.7f, 0.7f }, { 0.3f, 0.7f } } }; });
        editSlice ([this] (MappingSlice& s)
        {
            if (tool == Tool::warp)      { s.grid.clear(); s.setGridSize (s.columns, s.rows); }
            else if (tool == Tool::crop) s.crop = { 0.0f, 0.0f, 1.0f, 1.0f };
            else                         { s.corners = mapping::fittedSlice (canvasAspect() * s.crop.getWidth() / s.crop.getHeight(), outputAspect()).corners; s.keystoneX = s.keystoneY = 0.0f; }
        });
    };

    for (int i = 1; i <= MappingSlice::maxCells; ++i)
    {
        gridColumns.addItem (juce::String (i + 1) + " Punkte breit", i);
        gridRows.addItem (juce::String (i + 1) + " Punkte hoch", i);
    }
    gridColumns.onChange = gridRows.onChange = [this] { if (! refreshing) setGrid (gridColumns.getSelectedId(), gridRows.getSelectedId()); };
    smooth.onClick = [this] { editSlice ([this] (MappingSlice& s) { s.smooth = smooth.getToggleState(); }); };
    turns.addItemList ({ "Nicht gedreht", T8 ("90° rechts"), T8 ("180°"), T8 ("90° links") }, 1);
    turns.onChange = [this] { if (! refreshing) editSlice ([this] (MappingSlice& s) { s.turns = turns.getSelectedId() - 1; }); };
    flipX.onClick = [this] { editSlice ([this] (MappingSlice& s) { s.flipX = flipX.getToggleState(); }); };
    flipY.onClick = [this] { editSlice ([this] (MappingSlice& s) { s.flipY = flipY.getToggleState(); }); };
    maskMode.addItemList ({ T8 ("Inneres schwärzen"), "Nur Inneres zeigen" }, 1);
    maskMode.onChange = [this] { if (! refreshing) editMask ([this] (MappingMask& m) { m.showInside = maskMode.getSelectedId() == 2; }); };

    const auto forSlice = [this] (const char* name, double min, double max, double centre, const char* suffix, float MappingSlice::* field, float factor)
    {
        slider (sliceSliders, name, min, max, centre, suffix, [this, field, factor] (double x) { editSlice ([&] (MappingSlice& s) { s.*field = (float) x * factor; }); });
    };
    forSlice ("Keystone senkr.", -100, 100, 0, " %", &MappingSlice::keystoneY, 0.01f);
    forSlice ("Keystone waag.", -100, 100, 0, " %", &MappingSlice::keystoneX, 0.01f);
    for (int i = 0; i < 4; ++i)
    {
        static const char* const names[] { "Blende links", "Blende oben", "Blende rechts", "Blende unten" };
        slider (sliceSliders, names[i], 0, 50, 0, " %", [this, i] (double x) { editSlice ([&] (MappingSlice& s) { s.blend[(size_t) i] = (float) x * 0.01f; }); });
    }
    forSlice ("Blenden-Gamma", 1.0, 4.0, 2.2, "", &MappingSlice::gamma, 1.0f);
    forSlice ("Helligkeit", 0, 200, 100, " %", &MappingSlice::brightness, 0.01f);
    forSlice ("Rot", 0, 100, 100, " %", &MappingSlice::red, 0.01f);
    forSlice ("Grün", 0, 100, 100, " %", &MappingSlice::green, 0.01f);
    forSlice ("Blau", 0, 100, 100, " %", &MappingSlice::blue, 0.01f);
    slider (maskSliders, "Weiche Kante", 0, 20, 0, " %", [this] (double x) { editMask ([x] (MappingMask& m) { m.feather = (float) x * 0.01f; }); });

    list.setRowHeight (24);
    fillMonitors();
    video.addChangeListener (this);
    setWantsKeyboardFocus (true);
    setSize (1240, 780);
    selectOutput (0);
    timerCallback();
    startTimerHz (20);
}

MappingEditor::~MappingEditor()
{
    video.removeChangeListener (this);
    video.getEngine().setMappingView (-1);
}

juce::Slider& MappingEditor::slider (std::vector<std::unique_ptr<juce::Slider>>& group, const char* name, double min, double max, double centre, const char* suffix, std::function<void (double)> changed)
{
    auto s = std::make_unique<juce::Slider> (juce::Slider::LinearHorizontal, juce::Slider::TextBoxRight);
    s->setName (T8 (name));
    s->setTitle (T8 (name));
    s->setRange (min, max, max <= 4.0 ? 0.05 : max <= 50.0 ? 0.1 : 1.0);
    s->setTextBoxStyle (juce::Slider::TextBoxRight, false, 60, 20);
    s->setTextValueSuffix (T8 (suffix));
    s->setDoubleClickReturnValue (true, centre);
    s->setColour (juce::Slider::thumbColourId, colours::accent);
    s->onDragStart = [this] { beginGesture(); };
    s->onDragEnd = [this] { endGesture(); };
    s->onValueChange = [this, p = s.get(), changed] { if (! refreshing) changed (p->getValue()); };
    addAndMakeVisible (*s);
    group.push_back (std::move (s));
    return *group.back();
}

//==============================================================================
MappingSlice MappingEditor::slice() const
{
    const auto& all = screen().slices;
    if (const int i = selectedSlice(); i >= 0 && i < (int) all.size())
        return all[(size_t) i];
    auto s = mapping::fittedSlice (canvasAspect(), outputAspect());
    s.name = T8 ("Fläche 1");
    return s;
}

void MappingEditor::edit (const std::function<void (Mapping&)>& f)
{
    auto m = video.getMapping();
    f (m);
    if (m == video.getMapping())
        return;
    if (! gesture || ! std::exchange (gestureStored, true))
    {
        undoList.push_back (video.getMapping());
        if (undoList.size() > 100) undoList.erase (undoList.begin());
        redoList.clear();
    }
    video.setMapping (m);
    refresh();
}

void MappingEditor::editSlice (const std::function<void (MappingSlice&)>& f)
{
    const int i = selectedSlice();
    if (i < 0) return;
    edit ([&] (Mapping& m)
    {
        auto& all = m.screens[(size_t) output].slices;
        auto s = slice();
        const auto before = s;
        f (s);
        if (s == before) return;
        if (all.empty()) all.push_back (s);         // aus "Ganzes Bild" wird eine richtige Fläche
        else             all[(size_t) i] = s;
    });
}

void MappingEditor::editMask (const std::function<void (MappingMask&)>& f)
{
    if (const int i = selectedMask(); i >= 0)
        edit ([&] (Mapping& m) { f (m.screens[(size_t) output].masks[(size_t) i]); });
}

void MappingEditor::undo()
{
    if (undoList.empty()) return;
    redoList.push_back (video.getMapping());
    const auto m = undoList.back();
    undoList.pop_back();
    video.setMapping (m);
    refresh();
}

void MappingEditor::redo()
{
    if (redoList.empty()) return;
    undoList.push_back (video.getMapping());
    const auto m = redoList.back();
    redoList.pop_back();
    video.setMapping (m);
    refresh();
}

void MappingEditor::selectOutput (int i)
{
    output = juce::jlimit (0, (int) video.getMapping().screens.size() - 1, i);
    item = 0;
    activeHandle = -1;
    video.getEngine().setMappingView (output);
    refresh();
}

void MappingEditor::selectItem (int row)
{
    item = juce::jlimit (0, getNumRows() - 1, row);
    activeHandle = -1;
    refresh();
}

void MappingEditor::setTool (Tool t)
{
    tool = t;
    activeHandle = -1;
    if (t == Tool::warp && selectedSlice() >= 0 && slice().grid.empty()) setGrid (3, 3);
    refresh();
}

void MappingEditor::setGrid (int columns, int rows) { editSlice ([=] (MappingSlice& s) { s.setGridSize (columns, rows); }); }

void MappingEditor::addSlice()
{
    int added = 0;
    edit ([&] (Mapping& m)
    {
        auto& all = m.screens[(size_t) output].slices;
        if (all.empty()) { item = 0; all.push_back (slice()); }
        if ((int) all.size() >= Mapping::maxSlices) return;
        MappingSlice s;
        const float shift = (float) (all.size() % 5) * 0.03f;
        s.name = T8 ("Fläche ") + juce::String ((int) all.size() + 1);
        s.corners = { MapPoint { 0.25f + shift, 0.25f + shift }, { 0.65f + shift, 0.25f + shift }, { 0.65f + shift, 0.65f + shift }, { 0.25f + shift, 0.65f + shift } };
        all.push_back (s);
        added = (int) all.size() - 1;
    });
    if (added > 0) selectItem (added);
}

void MappingEditor::addMask()
{
    edit ([&] (Mapping& m)
    {
        auto& all = m.screens[(size_t) output].masks;
        if ((int) all.size() < Mapping::maxMasks)
            all.push_back ({ "Maske " + juce::String ((int) all.size() + 1), true, false, 0.0f, { { 0.3f, 0.3f }, { 0.7f, 0.3f }, { 0.7f, 0.7f }, { 0.3f, 0.7f } } });
    });
    selectItem (getNumRows() - 1);
}

void MappingEditor::removeItem()
{
    const int s = selectedSlice(), k = selectedMask();
    edit ([&] (Mapping& m)
    {
        auto& x = m.screens[(size_t) output];
        if (k >= 0)                             x.masks.erase (x.masks.begin() + k);
        else if (s < (int) x.slices.size())     x.slices.erase (x.slices.begin() + s);
    });
    selectItem (item);
}

void MappingEditor::duplicateItem()
{
    const int s = selectedSlice(), k = selectedMask();
    const auto name = [] (const juce::String& n) { return n + " Kopie"; };
    const auto original = slice();
    edit ([&] (Mapping& m)
    {
        auto& x = m.screens[(size_t) output];
        if (k >= 0 && (int) x.masks.size() < Mapping::maxMasks)
        {
            auto copy = x.masks[(size_t) k];
            copy.name = name (copy.name);
            for (auto& p : copy.points) p += MapPoint (0.03f, 0.03f);
            x.masks.push_back (copy);
        }
        else if (s >= 0 && (int) x.slices.size() < Mapping::maxSlices)
        {
            auto copy = original;
            copy.name = name (copy.name);
            for (auto& p : copy.corners) p += MapPoint (0.03f, 0.03f);
            if (x.slices.empty()) x.slices.push_back (original);
            x.slices.insert (x.slices.begin() + s + 1, copy);
        }
    });
    selectItem (k >= 0 ? getNumRows() - 1 : item + 1);
}

void MappingEditor::moveItem (int by)
{
    const int s = selectedSlice(), to = s + by;
    if (s < 0 || to < 0 || to >= (int) screen().slices.size()) return;
    edit ([&] (Mapping& m) { auto& all = m.screens[(size_t) output].slices; std::swap (all[(size_t) s], all[(size_t) to]); });
    selectItem (to);
}

void MappingEditor::askName (const juce::String& title, const juce::String& value, std::function<void (const juce::String&)> done)
{
    dialog = std::make_unique<juce::AlertWindow> (title, juce::String(), juce::MessageBoxIconType::NoIcon, this);
    dialog->addTextEditor ("name", value, "Name");
    dialog->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    dialog->addButton ("Abbrechen", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    dialog->enterModalState (true, juce::ModalCallbackFunction::create ([safe = SafePointer<MappingEditor> (this), done] (int result)
    {
        if (safe == nullptr || safe->dialog == nullptr) return;
        const auto text = safe->dialog->getTextEditorContents ("name").trim();
        safe->dialog.reset();
        if (result == 1 && text.isNotEmpty()) done (text);
    }), false);
}

void MappingEditor::showMenu()
{
    juce::PopupMenu m, spread, copy, sizes;
    const int count = (int) video.getMapping().screens.size();
    for (int percent : { 0, 5, 10, 15, 20, 25, 30 })
        spread.addItem (percent == 0 ? T8 ("ohne Überlappung") : juce::String (percent) + T8 (" % Überlappung mit weichen Kanten"), [this, percent] { edit ([percent] (Mapping& x) { mapping::spreadAcross (x.screens, (float) percent * 0.01f); }); selectItem (0); });
    m.addSubMenu (T8 ("Bild über alle Ausgänge verteilen"), spread, count > 1);
    for (int i = 0; i < count; ++i)
        if (i != output)
            copy.addItem ("Ausgang " + juce::String (i + 1), [this, i] { edit ([this, i] (Mapping& x) { x.screens[(size_t) i].slices = x.screens[(size_t) output].slices; x.screens[(size_t) i].masks = x.screens[(size_t) output].masks; }); });
    m.addSubMenu (T8 ("Flächen und Masken kopieren nach"), copy, count > 1);
    m.addSeparator();
    m.addItem ("Umbenennen ...", ! screen().slices.empty() || selectedMask() >= 0, false, [this]
    {
        const int k = selectedMask();
        askName ("Name", k >= 0 ? screen().masks[(size_t) k].name : slice().name, [this, k] (const juce::String& n)
        {
            if (k >= 0) editMask ([n] (MappingMask& x) { x.name = n; });
            else        editSlice ([n] (MappingSlice& x) { x.name = n; });
        });
    });
    m.addItem (T8 ("Keystone in die Ecken übernehmen"), selectedSlice() >= 0, false, [this] { editSlice ([] (MappingSlice& s) { s.bakeKeystone(); }); });
    m.addItem (T8 ("Maske als Ellipse"), selectedMask() >= 0, false, [this]
    {
        editMask ([] (MappingMask& x)
        {
            const auto b = juce::Rectangle<float>::findAreaContainingPoints (x.points.data(), (int) x.points.size());
            x.points.clear();
            for (int i = 0; i < 24; ++i) x.points.push_back ({ b.getCentreX() + b.getWidth() * 0.5f * std::sin ((float) i * juce::MathConstants<float>::twoPi / 24.0f), b.getCentreY() - b.getHeight() * 0.5f * std::cos ((float) i * juce::MathConstants<float>::twoPi / 24.0f) });
        });
    });
    m.addSeparator();
    m.addItem ("Bildschirme neu suchen", [this] { fillMonitors(); refresh(); });
    m.addItem ("Wiederholen", ! redoList.empty(), false, [this] { redo(); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (more).withDeletionCheck (*this));
}

//==============================================================================
void MappingEditor::fillMonitors()
{
    monitors = MonitorInfo::all();
    const juce::ScopedValueSetter<bool> guard (refreshing, true);
    monitor.clear (juce::dontSendNotification);
    for (int i = 0; i < (int) monitors.size(); ++i)
        monitor.addItem (monitors[(size_t) i].description(), i + 1);
}

void MappingEditor::refresh()
{
    const juce::ScopedValueSetter<bool> guard (refreshing, true);
    constexpr auto quiet = juce::dontSendNotification;
    const auto& m = video.getMapping();
    output = juce::jlimit (0, (int) m.screens.size() - 1, output);
    item = juce::jlimit (0, getNumRows() - 1, item);
    video.getEngine().setMappingView (output);

    outputs.clear (quiet);
    for (int i = 0; i < (int) m.screens.size(); ++i) outputs.addItem ("Ausgang " + juce::String (i + 1) + (m.screens[(size_t) i].enabled ? "" : " (aus)"), i + 1);
    outputs.setSelectedId (output + 1, quiet);
    addOutput.setEnabled ((int) m.screens.size() < Mapping::maxScreens);
    removeOutput.setEnabled (m.screens.size() > 1);
    enabled.setToggleState (screen().enabled, quiet);

    const auto name = video.getMonitor (output);
    int chosen = 0;
    bool primary = false;
    for (int i = 0; i < (int) monitors.size(); ++i)
        if (monitors[(size_t) i].name == name) { chosen = i + 1; primary = monitors[(size_t) i].primary; }
    monitor.setTextWhenNothingSelected (name.isEmpty() ? "kein freier Bildschirm" : "nicht angeschlossen");
    monitor.setSelectedId (chosen, quiet);

    // Den Bildschirm mit der Bedienoberfläche stellt Djing nicht um.
    modes = primary || chosen == 0 ? std::vector<DisplayMode>() : MonitorInfo::modes (name);
    const auto& mode = screen().mode;
    resolution.clear (quiet);
    resolution.addItem ("Wie in Windows", 1);
    hertz.clear (quiet);
    for (auto& x : modes)
    {
        const int id = x.width << 14 | x.height;
        if (resolution.indexOfItemId (id) < 0) resolution.addItem (juce::String (x.width) + " x " + juce::String (x.height), id);
        if (x.width == mode.width && x.height == mode.height && x.hertz > 0) hertz.addItem (juce::String (x.hertz) + " Hz", x.hertz);
    }
    resolution.setSelectedId (mode.isDefault() ? 1 : mode.width << 14 | mode.height, quiet);
    hertz.setSelectedId (mode.hertz, quiet);
    hertz.setTextWhenNothingSelected (juce::String (MonitorInfo::currentMode (name).hertz) + " Hz");
    resolution.setEnabled (! modes.empty());
    resolution.setTooltip (primary ? T8 ("Der Hauptbildschirm wird nur in Windows umgestellt.") : T8 ("Gilt, solange die Ausgabe läuft; danach stellt Djing den Bildschirm zurück."));
    hertz.setEnabled (! mode.isDefault());

    const auto names = video.getPresetNames();
    preset.clear (quiet);
    preset.addItemList (names, 1);
    if (const int i = names.indexOf (video.getPreset()); i >= 0) preset.setText (names[i] + (video.isPresetModified() ? T8 (" (geändert)") : juce::String()), quiet);
    deletePresetButton.setEnabled (names.contains (video.getPreset()));

    const bool isMask = selectedMask() >= 0;
    const auto s = slice();
    cornersButton.setToggleState (tool == Tool::corners, quiet);
    warpButton.setToggleState (tool == Tool::warp, quiet);
    cropButton.setToggleState (tool == Tool::crop, quiet);
    for (auto* b : { &cornersButton, &warpButton, &cropButton }) b->setEnabled (! isMask);
    undoButton.setEnabled (! undoList.empty());
    removeButton.setEnabled (isMask || ! screen().slices.empty());
    upButton.setEnabled (! isMask && item + 1 < (int) screen().slices.size());
    downButton.setEnabled (! isMask && item > 0);
    for (auto& x : sliceSliders) x->setVisible (! isMask);
    for (auto& x : maskSliders) x->setVisible (isMask);
    for (auto* x : std::initializer_list<juce::Component*> { &gridColumns, &gridRows, &smooth, &turns, &flipX, &flipY }) x->setVisible (! isMask);
    maskMode.setVisible (isMask);
    if (isMask)
    {
        const auto& k = screen().masks[(size_t) selectedMask()];
        maskMode.setSelectedId (k.showInside ? 2 : 1, quiet);
        maskSliders[0]->setValue (k.feather * 100.0, quiet);
    }
    else
    {
        gridColumns.setSelectedId (s.columns, quiet);
        gridRows.setSelectedId (s.rows, quiet);
        smooth.setToggleState (s.smooth, quiet);
        turns.setSelectedId (s.turns + 1, quiet);
        flipX.setToggleState (s.flipX, quiet);
        flipY.setToggleState (s.flipY, quiet);
        const double values[] { s.keystoneY * 100.0, s.keystoneX * 100.0, s.blend[0] * 100.0, s.blend[1] * 100.0, s.blend[2] * 100.0, s.blend[3] * 100.0, s.gamma, s.brightness * 100.0, s.red * 100.0, s.green * 100.0, s.blue * 100.0 };
        for (size_t i = 0; i < sliceSliders.size(); ++i) sliceSliders[i]->setValue (values[i], quiet);
    }
    list.updateContent();
    list.selectRow (item, false, true);
    list.repaint();
    repaint();
}

void MappingEditor::changeListenerCallback (juce::ChangeBroadcaster*) { if (! gesture) refresh(); }

void MappingEditor::timerCallback()
{
    status = video.getEngine().getStatus();
    canvas.repaint();
}

int MappingEditor::getNumRows() { return sliceCount() + (int) screen().masks.size(); }

void MappingEditor::selectedRowsChanged (int row)
{
    if (! refreshing && row >= 0 && row != item) selectItem (row);
}

void MappingEditor::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    if (e.x > 26) return;           // Häkchen links schaltet das Element
    selectItem (row);
    if (selectedMask() >= 0) editMask ([] (MappingMask& m) { m.enabled = ! m.enabled; });
    else                     editSlice ([] (MappingSlice& s) { s.enabled = ! s.enabled; });
}

void MappingEditor::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row >= getNumRows()) return;
    const int k = row - sliceCount();
    const auto& x = screen();
    const bool on = k >= 0 ? x.masks[(size_t) k].enabled : x.slices.empty() || x.slices[(size_t) row].enabled;
    if (selected) g.fillAll (colours::accent.withAlpha (0.28f));
    const auto box = juce::Rectangle<float> (7.0f, (float) h * 0.5f - 6.0f, 12.0f, 12.0f);
    g.setColour (colours::outline.brighter (0.4f));
    g.drawRect (box, 1.0f);
    if (on) { g.setColour (colours::accent); g.fillRect (box.reduced (3.0f)); }
    g.setColour (on ? colours::text : colours::dimText);
    g.setFont (uiFont (14.0f));
    const auto name = k >= 0 ? x.masks[(size_t) k].name : x.slices.empty() ? juce::String ("Ganzes Bild (unverzerrt)") : x.slices[(size_t) row].name;
    g.drawText (name, 28, 0, w - 90, h, juce::Justification::centredLeft, true);
    g.setColour (colours::dimText);
    g.setFont (uiFont (12.0f));
    g.drawText (k >= 0 ? "Maske" : T8 ("Fläche"), w - 60, 0, 52, h, juce::Justification::centredRight);
}

//==============================================================================
std::vector<MapPoint> MappingEditor::handles() const
{
    if (const int k = selectedMask(); k >= 0)
        return screen().masks[(size_t) k].points;
    const auto s = slice();
    if (tool == Tool::crop)
    {
        const auto c = s.crop;
        return { c.getTopLeft(), c.getTopRight(), c.getBottomRight(), c.getBottomLeft(), { c.getCentreX(), c.getY() }, { c.getRight(), c.getCentreY() }, { c.getCentreX(), c.getBottom() }, { c.getX(), c.getCentreY() } };
    }
    const auto corners = s.effectiveCorners();
    if (tool == Tool::corners)
        return { corners.begin(), corners.end() };
    std::vector<MapPoint> points;
    const Homography h (corners);
    for (int y = 0; y <= s.rows; ++y)
        for (int x = 0; x <= s.columns; ++x)
            points.push_back (h.map (s.warp ((float) x / (float) s.columns, (float) y / (float) s.rows)));
    return points;
}

void MappingEditor::moveHandle (int index, MapPoint p)
{
    p = { juce::jlimit (-1.0f, 2.0f, p.x), juce::jlimit (-1.0f, 2.0f, p.y) };
    if (selectedMask() >= 0)
        return editMask ([&] (MappingMask& m) { if (index < (int) m.points.size()) m.points[(size_t) index] = p; });
    editSlice ([&] (MappingSlice& s)
    {
        if (tool == Tool::crop)
        {
            p = { juce::jlimit (0.0f, 1.0f, p.x), juce::jlimit (0.0f, 1.0f, p.y) };
            constexpr float least = 0.02f;
            float l = s.crop.getX(), t = s.crop.getY(), r = s.crop.getRight(), b = s.crop.getBottom();
            if (index == 0 || index == 3 || index == 7) l = juce::jmin (p.x, r - least);
            if (index == 1 || index == 2 || index == 5) r = juce::jmax (p.x, l + least);
            if (index == 0 || index == 1 || index == 4) t = juce::jmin (p.y, b - least);
            if (index == 2 || index == 3 || index == 6) b = juce::jmax (p.y, t + least);
            s.crop = juce::Rectangle<float>::leftTopRightBottom (l, t, r, b);
            return;
        }
        if (tool == Tool::warp)
        {
            if (s.grid.empty()) s.setGridSize (s.columns, s.rows);
            if (index < (int) s.grid.size())
            {
                const auto q = Homography (s.effectiveCorners()).unmap (p);
                s.grid[(size_t) index] = { juce::jlimit (-2.0f, 3.0f, q.x), juce::jlimit (-2.0f, 3.0f, q.y) };
            }
            return;
        }
        // Gezogen wird die sichtbare Ecke; der Keystone geht dabei in die Ecken über.
        s.bakeKeystone();
        auto c = s.corners;
        c[(size_t) index] = p;
        if (mapping::isConvex (c)) s.corners = c;
    });
}

int MappingEditor::handleAt (juce::Point<float> p) const
{
    const auto all = handles();
    int best = -1;
    float distance = 12.0f;
    for (int i = 0; i < (int) all.size(); ++i)
        if (const float d = canvas.toScreen (all[(size_t) i]).getDistanceFrom (p); d < distance) { distance = d; best = i; }
    return best;
}

MapPoint MappingEditor::snapped (MapPoint p, bool free) const
{
    if (free) return p;
    const auto area = canvas.picture();
    const float rx = 7.0f / area.getWidth(), ry = 7.0f / area.getHeight();
    std::vector<MapPoint> targets { { 0, 0 }, { 1, 1 }, { 0.5f, 0.5f } };
    if (tool != Tool::crop || selectedMask() >= 0)
        for (int i = 0; i < (int) screen().slices.size(); ++i)
            if (i != selectedSlice())
                for (auto& c : screen().slices[(size_t) i].effectiveCorners()) targets.push_back (c);
    float bestX = rx, bestY = ry;
    auto result = p;
    for (auto& t : targets)
    {
        if (const float d = std::abs (t.x - p.x); d < bestX) { bestX = d; result.x = t.x; }
        if (const float d = std::abs (t.y - p.y); d < bestY) { bestY = d; result.y = t.y; }
    }
    return result;
}

bool MappingEditor::keyPressed (const juce::KeyPress& k)
{
    const auto mods = k.getModifiers();
    if (k == juce::KeyPress ('z', juce::ModifierKeys::commandModifier, 0)) { undo(); return true; }
    if (k == juce::KeyPress ('y', juce::ModifierKeys::commandModifier, 0)) { redo(); return true; }
    if (k.isKeyCode (juce::KeyPress::deleteKey))
    {
        if (const int m = selectedMask(); m >= 0 && activeHandle >= 0 && screen().masks[(size_t) m].points.size() > 3)
        {
            editMask ([this] (MappingMask& x) { x.points.erase (x.points.begin() + activeHandle); });
            activeHandle = -1;
        }
        else removeItem();
        return true;
    }
    juce::Point<float> step;
    if (k.isKeyCode (juce::KeyPress::leftKey))  step.x = -1.0f;
    if (k.isKeyCode (juce::KeyPress::rightKey)) step.x = 1.0f;
    if (k.isKeyCode (juce::KeyPress::upKey))    step.y = -1.0f;
    if (k.isKeyCode (juce::KeyPress::downKey))  step.y = 1.0f;
    const auto all = handles();
    if (step.isOrigin() || activeHandle < 0 || activeHandle >= (int) all.size())
        return false;
    // Ein Bildpunkt des Projektors, mit Umschalt zehn
    const auto size = tool == Tool::crop && selectedMask() < 0 ? video.getSize() : video.getOutputSize (output);
    if (mods.isShiftDown()) step *= 10.0f;
    moveHandle (activeHandle, all[(size_t) activeHandle] + MapPoint (step.x / (float) size.x, step.y / (float) size.y));
    return true;
}

//==============================================================================
juce::Rectangle<float> MappingEditor::Canvas::picture() const
{
    const bool crop = editor.tool == Tool::crop && editor.selectedMask() < 0;
    const float aspect = crop ? editor.canvasAspect() : editor.outputAspect();
    const auto area = getLocalBounds().toFloat().reduced ((float) getWidth() * 0.06f, (float) getHeight() * 0.06f);
    const float w = juce::jmin (area.getWidth(), area.getHeight() * aspect);
    return area.withSizeKeepingCentre (w, w / aspect);
}

void MappingEditor::Canvas::paint (juce::Graphics& g)
{
    g.fillAll (colours::sunken);
    const auto area = picture();
    const bool isMask = editor.selectedMask() >= 0, crop = editor.tool == Tool::crop && ! isMask;
    g.setColour (juce::Colours::black);
    g.fillRect (area);
    if (crop && editor.status.live.isValid())
    {
        // Das Live-Bild ist mit Balken auf 16:9 eingepasst.
        const auto& i = editor.status.live;
        const float a = editor.canvasAspect(), full = (float) i.getWidth() / (float) i.getHeight();
        const auto part = i.getBounds().withSizeKeepingCentre (juce::roundToInt ((float) i.getWidth() * juce::jmin (1.0f, a / full)), juce::roundToInt ((float) i.getHeight() * juce::jmin (1.0f, full / a)));
        const auto t = area.toNearestInt();
        g.drawImage (i, t.getX(), t.getY(), t.getWidth(), t.getHeight(), part.getX(), part.getY(), part.getWidth(), part.getHeight());
    }
    else if (! crop && editor.status.mapped.isValid() && editor.status.mappedOutput == editor.output)
        g.drawImage (editor.status.mapped, area);
    g.setColour (colours::outline.brighter (0.5f));
    g.drawRect (area.expanded (1.0f), 1.0f);

    const auto polygon = [this] (const std::vector<MapPoint>& points)
    {
        juce::Path p;
        for (size_t i = 0; i < points.size(); ++i) { const auto q = toScreen (points[i]); if (i == 0) p.startNewSubPath (q); else p.lineTo (q); }
        p.closeSubPath();
        return p;
    };
    if (! crop)
    {
        for (int i = 0; i < (int) editor.screen().slices.size(); ++i)
            if (i != editor.selectedSlice())
            {
                const auto c = editor.screen().slices[(size_t) i].effectiveCorners();
                g.setColour (colours::text.withAlpha (0.35f));
                g.strokePath (polygon ({ c.begin(), c.end() }), juce::PathStrokeType (1.0f));
            }
        for (int i = 0; i < (int) editor.screen().masks.size(); ++i)
            if (i != editor.selectedMask())
            {
                g.setColour (colours::warning.withAlpha (0.35f));
                g.strokePath (polygon (editor.screen().masks[(size_t) i].points), juce::PathStrokeType (1.0f));
            }
    }

    const auto points = editor.handles();
    const auto colour = isMask ? colours::warning : colours::accent;
    const auto line = [&] (const juce::Path& p) { g.setColour (juce::Colours::black.withAlpha (0.6f)); g.strokePath (p, juce::PathStrokeType (3.5f)); g.setColour (colour); g.strokePath (p, juce::PathStrokeType (1.5f)); };
    if (isMask)              line (polygon (points));
    else if (crop)           line (polygon ({ points[0], points[1], points[2], points[3] }));
    else
    {
        const auto s = editor.slice();
        const Homography h (s.effectiveCorners());
        juce::Path p;
        const auto curve = [&] (bool horizontal, float at)
        {
            for (int i = 0; i <= 32; ++i)
            {
                const float t = (float) i / 32.0f;
                const auto q = toScreen (h.map (horizontal ? s.warp (t, at) : s.warp (at, t)));
                if (i == 0) p.startNewSubPath (q); else p.lineTo (q);
            }
        };
        for (int y = 0; y <= s.rows; ++y)    curve (true, (float) y / (float) s.rows);
        for (int x = 0; x <= s.columns; ++x) curve (false, (float) x / (float) s.columns);
        line (p);
    }
    for (int i = 0; i < (int) points.size(); ++i)
    {
        const bool active = i == editor.activeHandle;
        const auto r = juce::Rectangle<float> (active ? 13.0f : 10.0f, active ? 13.0f : 10.0f).withCentre (toScreen (points[(size_t) i]));
        const bool round = isMask || editor.tool == Tool::warp;
        g.setColour (juce::Colours::black);
        round ? g.fillEllipse (r.expanded (1.5f)) : g.fillRect (r.expanded (1.5f));
        g.setColour (active ? juce::Colours::white : colour);
        round ? g.fillEllipse (r) : g.fillRect (r);
    }
}

void MappingEditor::Canvas::mouseMove (const juce::MouseEvent& e)
{
    const auto p = fromScreen (e.position);
    const bool crop = editor.tool == Tool::crop && editor.selectedMask() < 0;
    const bool inside = crop ? editor.slice().crop.contains (p) : editor.selectedSlice() >= 0 && editor.slice().contains (p);
    setMouseCursor (editor.handleAt (e.position) >= 0 ? juce::MouseCursor::CrosshairCursor : inside ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
}

void MappingEditor::Canvas::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    const auto p = fromScreen (e.position);
    editor.activeHandle = editor.handleAt (e.position);
    editor.draggingAll = false;
    if (editor.activeHandle < 0)
    {
        // Klick auf eine andere Fläche oder Maske wählt sie aus; die oberste zuerst. Die gewählte behält Vorrang.
        const auto inPolygon = [this, &e] (const std::vector<MapPoint>& points)
        {
            juce::Path path;
            for (size_t i = 0; i < points.size(); ++i) { const auto q = toScreen (points[i]); if (i == 0) path.startNewSubPath (q); else path.lineTo (q); }
            path.closeSubPath();
            return path.contains (e.position);
        };
        const bool crop = editor.tool == Tool::crop && editor.selectedMask() < 0;
        bool inside = crop ? editor.slice().crop.contains (p) : editor.selectedMask() >= 0 ? inPolygon (editor.handles()) : editor.slice().contains (p);
        if (! inside && ! crop)
        {
            int hit = -1;
            for (int i = (int) editor.screen().masks.size(); --i >= 0 && hit < 0;)
                if (inPolygon (editor.screen().masks[(size_t) i].points)) hit = editor.sliceCount() + i;
            for (int i = (int) editor.screen().slices.size(); --i >= 0 && hit < 0;)
                if (editor.screen().slices[(size_t) i].contains (p)) hit = i;
            if (hit >= 0) { editor.selectItem (hit); inside = true; }
        }
        editor.draggingAll = inside;
    }
    editor.dragStart = p;
    editor.dragMapping = editor.video.getMapping();
    editor.beginGesture();
    repaint();
}

void MappingEditor::Canvas::mouseDrag (const juce::MouseEvent& e)
{
    if (! e.mouseWasDraggedSinceMouseDown()) return;
    auto p = fromScreen (e.position);
    const bool free = e.mods.isAltDown();
    auto by = p - editor.dragStart;
    if (e.mods.isShiftDown()) { if (std::abs (by.x) * picture().getWidth() > std::abs (by.y) * picture().getHeight()) by.y = 0.0f; else by.x = 0.0f; p = editor.dragStart + by; }
    if (editor.activeHandle >= 0)
        editor.moveHandle (editor.activeHandle, e.mods.isShiftDown() ? p : editor.snapped (p, free));
    else if (editor.draggingAll)
    {
        // Immer vom Ausgangszustand aus rechnen, damit das Einrasten nichts verschluckt.
        const auto& start = editor.dragMapping.screens[(size_t) editor.output];
        if (const int k = editor.selectedMask(); k >= 0)
            editor.editMask ([&] (MappingMask& m) { m.points = start.masks[(size_t) k].points; for (auto& q : m.points) q += by; });
        else
            editor.editSlice ([&] (MappingSlice& s)
            {
                const auto original = start.slices.empty() ? mapping::fittedSlice (editor.canvasAspect(), editor.outputAspect()) : start.slices[(size_t) editor.selectedSlice()];
                if (editor.tool == Tool::crop)
                    s.crop = original.crop.withPosition (juce::jlimit (0.0f, 1.0f - original.crop.getWidth(), original.crop.getX() + by.x), juce::jlimit (0.0f, 1.0f - original.crop.getHeight(), original.crop.getY() + by.y));
                else
                {
                    const auto fixed = editor.snapped (original.corners[0] + by, free) - original.corners[0];
                    for (size_t i = 0; i < 4; ++i) s.corners[i] = original.corners[i] + fixed;
                }
            });
    }
    repaint();
}

void MappingEditor::Canvas::mouseUp (const juce::MouseEvent&)
{
    editor.endGesture();
    editor.refresh();
}

void MappingEditor::Canvas::mouseDoubleClick (const juce::MouseEvent& e)
{
    // Maske: Doppelklick auf eine Kante setzt einen Punkt, auf einen Punkt entfernt ihn.
    if (editor.selectedMask() < 0) return;
    const int hit = editor.handleAt (e.position);
    const auto points = editor.handles();
    if (hit >= 0)
    {
        if (points.size() > 3) editor.editMask ([hit] (MappingMask& m) { m.points.erase (m.points.begin() + hit); });
        editor.activeHandle = -1;
        return;
    }
    if ((int) points.size() >= Mapping::maxMaskPoints) return;
    int edge = -1;
    float best = 14.0f;
    juce::Point<float> at;
    for (int i = 0; i < (int) points.size(); ++i)
    {
        const juce::Line<float> l (toScreen (points[(size_t) i]), toScreen (points[((size_t) i + 1) % points.size()]));
        juce::Point<float> q;
        if (const float d = l.getDistanceFromPoint (e.position, q); d < best) { best = d; edge = i; at = q; }
    }
    if (edge < 0) return;
    editor.editMask ([&] (MappingMask& m) { m.points.insert (m.points.begin() + edge + 1, fromScreen (at)); });
    editor.activeHandle = edge + 1;
}

//==============================================================================
void MappingEditor::resized()
{
    auto area = getLocalBounds().reduced (10);
    const auto place = [] (juce::Rectangle<int>& r, juce::Component& c, int w) { c.setBounds (r.removeFromLeft (w)); r.removeFromLeft (6); };
    auto r = area.removeFromTop (26);
    place (r, outputs, 130); place (r, addOutput, 26); place (r, removeOutput, 26); place (r, monitor, 250); place (r, resolution, 130); place (r, hertz, 90); place (r, enabled, 150);
    blackout.setBounds (r.removeFromRight (90)); r.removeFromRight (6);
    out.setBounds (r.removeFromRight (90));
    area.removeFromTop (6);
    r = area.removeFromTop (26);
    place (r, preset, 188); place (r, savePresetButton, 110); place (r, deletePresetButton, 76); r.removeFromLeft (16);
    pattern.setBounds (r.removeFromLeft (170)); r.removeFromLeft (22);
    place (r, cornersButton, 78); place (r, warpButton, 78); place (r, cropButton, 88);
    more.setBounds (r.removeFromRight (90)); r.removeFromRight (6);
    undoButton.setBounds (r.removeFromRight (100));
    area.removeFromTop (8);

    auto side = area.removeFromRight (sideWidth);
    area.removeFromRight (10);
    canvas.setBounds (area.withTrimmedBottom (24));

    const auto half = [] (juce::Rectangle<int> x, juce::Component& a, juce::Component& b) { a.setBounds (x.removeFromLeft (x.getWidth() / 2 - 3)); b.setBounds (x.withTrimmedLeft (6)); };
    const auto row = [] (juce::Rectangle<int>& x) { auto y = x.removeFromTop (rowHeight); x.removeFromTop (rowGap); return y; };
    const int needed = (rowHeight + rowGap) * 18 + 8;
    list.setBounds (side.removeFromTop (juce::jmax (72, side.getHeight() - needed)));
    side.removeFromTop (6);
    auto buttons = row (side);
    for (auto* b : { &addSliceButton, &addMaskButton, &duplicateButton, &removeButton }) { b->setBounds (buttons.removeFromLeft (sideWidth / 4 - 3)); buttons.removeFromLeft (4); }
    buttons = row (side);
    for (auto* b : { &upButton, &downButton, &resetButton }) { b->setBounds (buttons.removeFromLeft (sideWidth / 3 - 3)); buttons.removeFromLeft (4); }
    side.removeFromTop (2);
    properties = side;
    auto x = side;
    half (row (x), gridColumns, gridRows);
    half (row (x), smooth, turns);
    half (row (x), flipX, flipY);
    for (auto& s : sliceSliders) s->setBounds (row (x).withTrimmedLeft (nameWidth));
    x = side;
    maskMode.setBounds (row (x));
    for (auto& s : maskSliders) s->setBounds (row (x).withTrimmedLeft (nameWidth));
}

void MappingEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    g.setFont (uiFont (13.0f));
    g.setColour (colours::text);
    for (auto* group : { &sliceSliders, &maskSliders })
        for (auto& s : *group)
            if (s->isVisible()) g.drawText (s->getName(), s->getBounds().withX (properties.getX()).withWidth (nameWidth), juce::Justification::centredLeft);
    g.setColour (colours::dimText);
    const auto hint = selectedMask() >= 0 ? T8 ("Punkte ziehen  ·  Doppelklick auf eine Kante setzt einen Punkt, auf einen Punkt entfernt ihn  ·  innen ziehen verschiebt die Maske")
                    : tool == Tool::crop ? T8 ("Rahmen über dem Videobild ziehen: Nur dieser Teil erscheint auf der Fläche")
                    : tool == Tool::warp ? T8 ("Kontrollpunkte ziehen, um das Bild an gewölbte oder unebene Flächen anzupassen")
                                         : T8 ("Ecken ziehen verzerrt, innen ziehen verschiebt");
    g.drawText (hint + T8 ("  ·  Pfeiltasten: 1 Bildpunkt, mit Umschalt 10  ·  Alt: ohne Einrasten"), canvas.getBounds().withY (canvas.getBottom() + 4).withHeight (20), juce::Justification::centredLeft, true);
}

namespace
{
struct MappingWindow : juce::DocumentWindow
{
    MappingWindow (ControlRegistry& r, VideoManager& v, juce::Component* parent) : DocumentWindow ("Projektionsmapping", colours::panel, allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new MappingEditor (r, v), true);
        setResizable (true, false);
        setResizeLimits (1060, 700, 8000, 8000);
        centreAroundComponent (parent, getWidth(), getHeight());
        setVisible (true);
    }
    void closeButtonPressed() override { juce::MessageManager::callAsync ([] { closeMappingEditor(); }); }
};
std::unique_ptr<MappingWindow> mappingWindow;
}

void showMappingEditor (ControlRegistry& r, VideoManager& v, juce::Component* parent)
{
    if (mappingWindow != nullptr)
    {
        if (mappingWindow->isMinimised()) mappingWindow->setMinimised (false);
        return mappingWindow->toFront (true);
    }
    mappingWindow = std::make_unique<MappingWindow> (r, v, parent != nullptr ? parent->getTopLevelComponent() : nullptr);
}

void closeMappingEditor() { mappingWindow.reset(); }
}
