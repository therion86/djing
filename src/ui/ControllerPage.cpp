#include "ControllerPage.h"
#include "Theme.h"
#include <map>

namespace dj
{
ControllerPage::ControllerPage (ControlRegistry& r, ControllerManager& m) : registry (r), manager (m)
{
    deviceBox.onChange = [this] { if (! updating) { current = device(); selected = -1; refresh(); } };
    learnNew.setTooltip (T8 ("Funktion wählen, danach das Element am Controller bewegen"));
    learnNew.onClick = [this] { functionMenu ([this] (juce::String id) { manager.learn (id); }).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (learnNew)); };
    exportButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Belegung exportieren", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (juce::File::createLegalFileName (current) + ".json"), "*.json");
        chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting, [this] (const juce::FileChooser& c)
        {
            if (c.getResult() != juce::File())
                if (const auto result = manager.exportMapping (current, c.getResult()); result.failed()) signal.setText (result.getErrorMessage(), juce::dontSendNotification);
        });
    };
    importButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Belegung importieren", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory), "*.json");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c)
        {
            if (c.getResult().existsAsFile())
                if (const auto result = manager.importMapping (current, c.getResult()); result.failed()) signal.setText (result.getErrorMessage(), juce::dontSendNotification);
        });
    };
    reset.setTooltip (T8 ("Setzt auf die mitgelieferte Belegung zurück. Die eigene bleibt als .alt-Datei erhalten."));
    reset.onClick = [this] { selected = -1; manager.restoreProfile (current); };

    auto& header = table.getHeader();
    header.addColumn ("Element", 1, 190, 60, -1, juce::TableHeaderComponent::notSortable);
    header.addColumn ("Funktion", 2, 330, 60, -1, juce::TableHeaderComponent::notSortable);
    header.addColumn ("Art", 3, 130, 40, -1, juce::TableHeaderComponent::notSortable);
    header.setStretchToFitActive (true);
    table.setRowHeight (22);
    table.setHeaderHeight (22);

    mode.addItemList ({ "Taste", "Regler", "Endlosregler" }, 1);
    mode.onChange = [this] { edit ([this] (auto& b) { b.mode = (BindingMode) (mode.getSelectedId() - 1); }); };
    action.addItemList ({ "automatisch", "umschalten", "nur gehalten", "auf Wert setzen" }, 1);
    action.onChange = [this] { edit ([this] (auto& b) { b.action = (ButtonAction) (action.getSelectedId() - 1); }); };
    code.addItemList ({ "1 / 127", "1 / 65", "65 / 63" }, 1);
    code.setTooltip ("So sendet der Endlosregler einen Schritt vor / einen Schritt zurück");
    code.onChange = [this] { edit ([this] (auto& b) { b.code = (RelativeCode) (code.getSelectedId() - 1); }); };
    target.onClick = [this] { functionMenu ([this] (juce::String id) { edit ([id] (auto& b) { b.target = id; }); }).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target)); };
    relearn.onClick = [this] { if (selected >= 0) manager.learn (bindings[(size_t) selected].target); };
    remove.onClick = [this] { removeSelected(); };
    shift.onClick = [this]    { edit ([this] (auto& b) { b.shift = shift.getToggleState(); }); };
    invert.onClick = [this]   { edit ([this] (auto& b) { b.invert = invert.getToggleState(); }); };
    takeover.onClick = [this] { edit ([this] (auto& b) { b.softTakeover = takeover.getToggleState(); }); };
    takeover.setTooltip (T8 ("Der Regler wirkt erst, wenn er den Wert auf dem Bildschirm erreicht hat. So springt nichts."));
    motor.onClick = [this]    { edit ([this] (auto& b) { b.motor = motor.getToggleState(); }); };
    feedback.onClick = [this] { edit ([this] (auto& b) { b.feedback = feedback.getToggleState(); }); };

    const auto slider = [this] (juce::Slider& s, double min, double max, double step, std::function<void (Binding&, double)> apply)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 44, 20);
        s.setRange (min, max, step);
        s.setColour (juce::Slider::thumbColourId, colours::accent);
        // Erst beim Loslassen speichern
        s.setChangeNotificationOnlyOnRelease (true);
        s.onValueChange = [this, &s, apply] { edit ([&s, apply] (auto& b) { apply (b, s.getValue()); }); };
    };
    slider (sensitivity, 0.05, 10.0, 0.05, [] (auto& b, double v) { b.sensitivity = v; });
    sensitivity.setSkewFactorFromMidPoint (1.0);
    slider (amount, 0.0, 100.0, 1.0, [] (auto& b, double v) { b.amount = v * 0.01; });
    amount.setTextValueSuffix (" %");
    slider (ledOn, 0.0, 127.0, 1.0, [] (auto& b, double v) { b.ledOn = (int) v; });
    slider (ledOff, 0.0, 127.0, 1.0, [] (auto& b, double v) { b.ledOff = (int) v; });

    for (auto* l : { &status, &note, &signal, &sensitivityLabel, &ledLabel })
    {
        l->setFont (uiFont (13.0f));
        l->setColour (juce::Label::textColourId, colours::dimText);
    }
    signal.setColour (juce::Label::textColourId, colours::accent);
    note.setJustificationType (juce::Justification::topLeft);
    ledLabel.setText ("LED-Wert an / aus", juce::dontSendNotification);

    for (auto* c : std::initializer_list<juce::Component*> { &deviceBox, &mode, &action, &code, &learnNew, &importButton, &exportButton, &reset, &target, &relearn, &remove, &shift, &invert, &takeover,
                                                             &motor, &feedback, &sensitivity, &amount, &ledOn, &ledOff, &status, &note, &signal, &sensitivityLabel, &ledLabel, &table })
        addAndMakeVisible (c);
    manager.addChangeListener (this);
    refresh();
    startTimerHz (15);
}

ControllerPage::~ControllerPage()
{
    manager.removeChangeListener (this);
    if (manager.getLearnTarget().isNotEmpty() && ! registry.get ("controller.learn").isOn())
        manager.learn ({});
}

juce::String ControllerPage::device() const
{
    const int i = deviceBox.getSelectedId() - 1;
    return i >= 0 && i < (int) devices.size() ? devices[(size_t) i].key : juce::String();
}

void ControllerPage::refresh()
{
    const juce::ScopedValueSetter<bool> guard (updating, true);
    devices = manager.getDevices();
    deviceBox.clear (juce::dontSendNotification);
    int index = -1;
    for (int i = 0; i < (int) devices.size(); ++i)
    {
        deviceBox.addItem (devices[(size_t) i].key, i + 1);
        if (devices[(size_t) i].key == current) index = i;
    }
    if (index < 0 && ! devices.empty()) index = 0;
    deviceBox.setSelectedId (index + 1, juce::dontSendNotification);
    deviceBox.setTextWhenNothingSelected ("Kein Controller angeschlossen");
    current = device();

    const auto* info = index >= 0 ? &devices[(size_t) index] : nullptr;
    status.setText (info != nullptr ? info->status : T8 ("Gerät per USB anschließen, es erscheint hier von selbst."), juce::dontSendNotification);
    note.setText (info != nullptr ? info->note : juce::String(), juce::dontSendNotification);
    const bool usable = info != nullptr && info->usable;
    for (auto* c : std::initializer_list<juce::Component*> { &learnNew, &importButton, &exportButton })
        c->setEnabled (usable);
    reset.setEnabled (usable && info->customised);

    const auto old = selected >= 0 && selected < (int) bindings.size() ? bindings[(size_t) selected] : Binding();
    const auto count = bindings.size();
    bindings = manager.getBindings (current);
    if (bindings.size() > count && count > 0) selected = (int) bindings.size() - 1;     // neu angelernt
    else if (const auto it = std::find (bindings.begin(), bindings.end(), old); it != bindings.end()) selected = (int) (it - bindings.begin());
    selected = juce::jmin (selected, (int) bindings.size() - 1);
    table.updateContent();
    if (selected >= 0) table.selectRow (selected, false, true); else table.deselectAllRows();
    table.repaint();
    showBinding (selected);
    timerCallback();
    resized();
}

void ControllerPage::showBinding (int row)
{
    const juce::ScopedValueSetter<bool> guard (updating, true);
    selected = row < (int) bindings.size() ? row : -1;
    const bool any = selected >= 0;
    const Binding b = any ? bindings[(size_t) selected] : Binding();
    const auto quiet = juce::dontSendNotification;
    target.setButtonText (any ? registry.get (b.target).spec.name : T8 ("Zeile auswählen"));
    mode.setSelectedId ((int) b.mode + 1, quiet);
    action.setSelectedId ((int) b.action + 1, quiet);
    code.setSelectedId ((int) b.code + 1, quiet);
    shift.setToggleState (b.shift, quiet);
    invert.setToggleState (b.invert, quiet);
    takeover.setToggleState (b.softTakeover, quiet);
    motor.setToggleState (b.motor, quiet);
    feedback.setToggleState (b.feedback, quiet);
    sensitivity.setValue (b.sensitivity, quiet);
    amount.setValue (b.amount * 100.0, quiet);
    ledOn.setValue (b.ledOn, quiet);
    ledOff.setValue (b.ledOff, quiet);

    const bool button = b.mode == BindingMode::button, absolute = b.mode == BindingMode::absolute, relative = b.mode == BindingMode::relative;
    const bool midi = b.source.containsChar (':');
    const auto show = [any] (juce::Component& c, bool visible) { c.setVisible (visible); c.setEnabled (any); };
    for (auto* c : std::initializer_list<juce::Component*> { &target, &mode, &relearn, &remove, &shift, &invert }) c->setEnabled (any);
    mode.setEnabled (any && midi);
    show (action, button);
    show (code, relative);
    show (takeover, absolute);
    show (motor, absolute && midi);
    show (feedback, button);
    show (sensitivity, relative);
    show (amount, button && b.action == ButtonAction::set);
    sensitivityLabel.setText (relative ? "Empfindlichkeit" : "Zielwert", quiet);
    sensitivityLabel.setVisible (relative || amount.isVisible());
    for (auto* c : std::initializer_list<juce::Component*> { &ledOn, &ledOff, &ledLabel }) show (*c, button && midi && b.feedback);
}

void ControllerPage::edit (const std::function<void (Binding&)>& change)
{
    if (updating || selected < 0 || selected >= (int) bindings.size())
        return;
    auto list = bindings;
    change (list[(size_t) selected]);
    if (list == bindings)
        return;
    bindings = list;                        // Auswahl bleibt beim Auffrischen erhalten
    manager.setBindings (current, std::move (list));
}

void ControllerPage::removeSelected()
{
    if (selected < 0 || selected >= (int) bindings.size())
        return;
    auto list = bindings;
    list.erase (list.begin() + selected);
    manager.setBindings (current, std::move (list));
}

juce::PopupMenu ControllerPage::functionMenu (std::function<void (juce::String)> chosen) const
{
    // Gruppen ergeben sich aus dem Namen: "Deck A: Play/Pause"
    std::map<juce::String, juce::PopupMenu> groups;
    juce::StringArray order;
    for (auto& c : registry.all())
    {
        if (! c->isImplemented() || c->spec.id == "controller.learn")
            continue;
        const auto group = c->spec.name.contains (": ") ? c->spec.name.upToFirstOccurrenceOf (": ", false, false)
                         : c->spec.id.startsWith ("ui.") || c->spec.id.startsWith ("nowplaying") ? T8 ("Oberfläche") : c->spec.id.startsWith ("mixer.") ? "Mixer" : "Allgemein";
        order.addIfNotAlreadyThere (group);
        groups[group].addItem (c->spec.name.contains (": ") ? c->spec.name.fromFirstOccurrenceOf (": ", false, false) : c->spec.name, [chosen, id = c->spec.id] { chosen (id); });
    }
    juce::PopupMenu m;
    for (auto& g : order) m.addSubMenu (g, groups[g]);
    return m;
}

void ControllerPage::timerCallback()
{
    const auto learning = manager.getLearnTarget();
    const auto text = learning.isNotEmpty() ? registry.get (learning).spec.name + T8 (": jetzt am Controller bewegen oder drücken ...")
                                            : manager.getLastSignal (current);
    if (text.isNotEmpty())
        signal.setText (text, juce::dontSendNotification);
}

void ControllerPage::paintRowBackground (juce::Graphics& g, int row, int w, int h, bool isSelected)
{
    if (isSelected || row % 2 == 1)
    {
        g.setColour (isSelected ? colours::accent.withAlpha (0.28f) : colours::panel.withAlpha (0.7f));
        g.fillRect (0, 0, w, h);
    }
}

void ControllerPage::paintCell (juce::Graphics& g, int row, int column, int w, int h, bool)
{
    if (row >= (int) bindings.size())
        return;
    const auto& b = bindings[(size_t) row];
    const auto text = column == 1 ? (b.shift ? "Shift + " : "") + manager.describe (current, b.source)
                    : column == 2 ? registry.get (b.target).spec.name
                                  : juce::StringArray { "Taste", "Regler", "Endlosregler" }[(int) b.mode];
    g.setColour (column == 2 ? colours::text : colours::dimText);
    g.setFont (uiFont (13.0f));
    g.drawText (text, 6, 0, w - 8, h, juce::Justification::centredLeft, true);
}

void ControllerPage::resized()
{
    auto area = getLocalBounds().reduced (12, 10);
    const auto row = [&area] (int h = 24) { auto r = area.removeFromTop (h); area.removeFromTop (5); return r; };
    auto r = row();
    reset.setBounds (r.removeFromRight (80));          r.removeFromRight (5);
    exportButton.setBounds (r.removeFromRight (90));   r.removeFromRight (5);
    importButton.setBounds (r.removeFromRight (90));   r.removeFromRight (5);
    learnNew.setBounds (r.removeFromRight (120));      r.removeFromRight (8);
    deviceBox.setBounds (r);
    r = row (20);
    signal.setBounds (r.removeFromRight (r.getWidth() / 2));
    status.setBounds (r);
    const bool hasNote = note.getText().isNotEmpty();
    note.setVisible (hasNote);
    if (hasNote) note.setBounds (row (36));

    auto editor = area.removeFromBottom (24 * 3 + 5 * 2);
    area.removeFromBottom (6);
    table.setBounds (area);
    const auto line = [&editor] { auto l = editor.removeFromTop (24); editor.removeFromTop (5); return l; };
    r = line();
    remove.setBounds (r.removeFromRight (80));   r.removeFromRight (5);
    relearn.setBounds (r.removeFromRight (110)); r.removeFromRight (5);
    mode.setBounds (r.removeFromRight (120));    r.removeFromRight (5);
    target.setBounds (r);
    r = line();
    shift.setBounds (r.removeFromLeft (120));
    invert.setBounds (r.removeFromLeft (105));
    takeover.setBounds (r.withWidth (125));
    motor.setBounds (r.withTrimmedLeft (130).withWidth (110));
    feedback.setBounds (r.withWidth (70));
    action.setBounds (r.withTrimmedLeft (75).withWidth (150));
    code.setBounds (r.withWidth (120));
    r = line();
    sensitivityLabel.setBounds (r.removeFromLeft (110));
    sensitivity.setBounds (r.withWidth (220));
    amount.setBounds (r.withWidth (180));
    auto led = r.removeFromRight (420);
    ledLabel.setBounds (led.removeFromLeft (120));
    ledOn.setBounds (led.removeFromLeft (148));
    ledOff.setBounds (led);
}

void ControllerPage::paint (juce::Graphics&) {}
}
