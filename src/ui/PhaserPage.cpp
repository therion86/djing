#include "PhaserPage.h"

namespace dj
{
using namespace light;
using namespace lightui;
namespace
{
constexpr std::array<double, 10> lengths { 0.5, 1.0, 2.0, 4.0, 8.0, 16.0, 32.0, 64.0, 3.0, 6.0 };
constexpr int previewLamps = 8;

void setUp (juce::Slider& s, double low, double high, double step, const juce::String& suffix = {})
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 58, 22);
    s.setRange (low, high, step);
    s.setTextValueSuffix (suffix);
    s.setColour (juce::Slider::thumbColourId, colours::accent);
}
}

/** Acht gedachte Lampen, gerechnet mit demselben Code wie die echten. */
struct PhaserPage::Preview : juce::Component
{
    explicit Preview (LightManager& m) : light (m)
    {
        setName ("Vorschau");
        setInterceptsMouseClicks (false, false);
        const auto mode = std::make_shared<Mode> (modeFromSlots ("Vorschau", { { "Dimmer", 255 }, { "ColorAdd_R", 255 }, { "ColorAdd_G", 255 }, { "ColorAdd_B", 255 }, { "Pan", 128 }, { "PanFine" }, { "Tilt", 128 }, { "TiltFine" } }));
        for (int i = 0; i < previewLamps; ++i)
        {
            Fixture f;
            f.id = i + 1;
            f.mode = mode;
            f.reset();
            lamps.push_back (f);
        }
    }
    void set (const Phaser& p)
    {
        PhaserPool pool;
        pool[0] = p;
        for (int i = 0; i < previewLamps; ++i)
        {
            auto& f = lamps[(size_t) i];
            f.reset();
            for (const int q : p.parameters())
                for (const int c : channelsFor (f, q)) f.touched[(size_t) c] = Touch { Touch::hand, 0, { 1, i, previewLamps }, nullptr, 0.0 };
            bindWaves (f, pool);
        }
        repaint();
    }
    void paint (juce::Graphics& g) override
    {
        const auto area = getLocalBounds().toFloat();
        g.setColour (colours::sunken);
        g.fillRoundedRectangle (area, 4.0f);
        compose (lamps, {}, light.moment());
        const float cell = area.getWidth() / (float) previewLamps, radius = juce::jmin (cell, area.getHeight()) * 0.2f;
        for (int i = 0; i < previewLamps; ++i)
        {
            const auto& f = lamps[(size_t) i];
            const auto v = [&f] (int p) { return (float) getParameter (f, p).value_or (0.0); };
            const auto centre = juce::Point<float> (cell * ((float) i + 0.5f), area.getCentreY());
            const auto at = centre + juce::Point<float> ((v (8) - 0.5f) * cell * 1.4f, (0.5f - v (9)) * area.getHeight() * 1.2f);
            const auto dot = juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (at);
            const auto c = juce::Colour::fromFloatRGBA (v (2), v (3), v (4), 1.0f);
            const auto level = v (0);
            g.setColour (c.withAlpha (0.25f * level));
            g.fillEllipse (dot.expanded (radius * 0.5f));
            g.setColour (c.withAlpha (level));
            g.fillEllipse (dot);
            g.setColour (colours::outline);
            g.drawEllipse (dot, 1.0f);
        }
    }
    LightManager& light;
    std::vector<Fixture> lamps;
};

struct PhaserPage::ValueRow : juce::Component
{
    ValueRow (PhaserPage& p, int which) : parameter (which)
    {
        const bool around = p.shown.relative && (which == 8 || which == 9);
        setUp (slider, around ? -100.0 : 0.0, 100.0, 1.0, " %");
        slider.onValueChange = [this, &p]
        {
            if (! p.filling) p.change ([this, &p] (Phaser& x) { x.steps[(size_t) p.step].values[parameter] = slider.getValue() / 100.0; }, ! slider.isMouseButtonDown());
        };
        slider.onDragEnd = [&p] { p.change ([] (Phaser&) {}); };
        remove.setTooltip ("Diesen Wert aus allen Schritten entfernen");
        remove.onClick = [this, &p]
        {
            juce::MessageManager::callAsync ([safe = SafePointer<PhaserPage> (&p), q = parameter] { if (safe != nullptr && safe->shown.parameters().size() > 1) safe->change ([q] (Phaser& x) { for (auto& s : x.steps) s.values.erase (q); }); });
        };
        addAndMakeVisible (slider);
        addAndMakeVisible (remove);
    }
    void resized() override
    {
        auto r = getLocalBounds().withTrimmedLeft (80);
        remove.setBounds (r.removeFromRight (26).reduced (0, 2));
        slider.setBounds (r.withTrimmedRight (4));
    }
    void paint (juce::Graphics& g) override
    {
        g.setColour (colours::text);
        g.setFont (uiFont (13.0f));
        g.drawText (T8 (lightParameters[(size_t) parameter].name), 2, 0, 78, getHeight(), juce::Justification::centredLeft, true);
    }
    const int parameter;
    juce::Slider slider;
    juce::TextButton remove { "x" };
};

//==============================================================================
PhaserPage::PhaserPage (ControlRegistry& r, LightManager& m)
    : registry (r), light (m), follow (r, "light.follow", "FOLGT DER MUSIK", colours::accent), tap (r, "light.tap", "TAP", colours::accent), songs (r, "light.songs", "LICHT ZUM SONG", colours::accent),
      bpm (r, "light.bpm", {}, colours::accent, BoundSlider::Style::horizontal), soundGain (r, "light.sound.gain", {}, colours::accent, BoundSlider::Style::horizontal), soundFall (r, "light.sound.fall", {}, colours::accent, BoundSlider::Style::horizontal), speed (r, "light.speed", { T8 ("Tempo × ¼"), T8 ("Tempo × ½"), T8 ("Tempo × 1"), T8 ("Tempo × 2"), T8 ("Tempo × 4") }),
      preview (std::make_unique<Preview> (m))
{
    setName ("Effekte");
    list.setRowHeight (22);
    prepare (name, "Name", 40);
    for (size_t i = 0; i < lengths.size(); ++i) beats.addItem (juce::String (lengths[i]).replaceCharacter ('.', ',') + (lengths[i] <= 1.0 ? " Schlag" : T8 (" Schläge")), (int) i + 1);
    drive.addItemList ({ "Takt (BPM)", "Bass", "Mitten", T8 ("Höhen"), "Gesamter Sound" }, 1);
    drive.setTooltip (T8 ("Was den Effekt bewegt. Bei Sound ist leise der erste und laut der letzte Schritt."));
    direction.addItemList ({ T8 ("vorwärts"), T8 ("rückwärts"), "hin und her", T8 ("zufällig") }, 1);
    curve.addItemList ({ "gerade", "weich", "rund (Kreise)" }, 1);
    addValue.setTextWhenNothingSelected (T8 ("Wert hinzufügen ..."));
    setUp (spread, 0.0, 720.0, 5.0, T8 ("°"));
    setUp (groups, 0.0, 16.0, 1.0);
    groups.textFromValueFunction = [] (double v) { return v < 0.5 ? juce::String ("aus") : "jede " + juce::String ((int) v) + "."; };
    setUp (blocks, 1.0, 16.0, 1.0);
    setUp (wings, 1.0, 8.0, 1.0);
    setUp (size, 0.0, 50.0, 0.5, " %");
    setUp (width, 5.0, 400.0, 5.0, " %");
    setUp (transition, 0.0, 100.0, 5.0, " %");
    spread.setTooltip (T8 ("Verteilung über die Lampen: 0° = alle gleich, 360° = ein ganzer Umlauf über alle"));
    groups.setTooltip (T8 ("Jede n-te Lampe läuft gleich"));
    blocks.setTooltip ("So viele Nachbarn laufen gemeinsam");
    wings.setTooltip ("Gespiegelte Abschnitte, 2 = von beiden Seiten zur Mitte");
    size.setTooltip (T8 ("Ausschlag der Bewegung, gemessen am ganzen Weg der Lampe"));
    width.setTooltip (T8 ("Dauer dieses Schritts im Verhältnis zu den anderen"));
    transition.setTooltip (T8 ("Anteil des Schritts, in dem übergeblendet wird; 0 % springt"));
    solo.setTooltip (T8 ("Schritt 1 dauert genau so lange, bis die nächste Lampe dran ist, egal wie viele es sind"));
    take.setTooltip (T8 ("Die Handwerte der ersten gewählten Lampe werden der Inhalt dieses Schritts"));

    const auto bind = [this] (juce::Slider& s, std::function<void (Phaser&, double)> set)
    {
        s.onValueChange = [this, &s, set] { if (! filling) change ([&] (Phaser& p) { set (p, s.getValue()); }, ! s.isMouseButtonDown()); };
        s.onDragEnd = [this] { change ([] (Phaser&) {}); };
    };
    bind (spread, [] (Phaser& p, double v) { p.spread = v / 360.0; });
    bind (groups, [] (Phaser& p, double v) { p.groups = (int) v; });
    bind (blocks, [] (Phaser& p, double v) { p.blocks = (int) v; });
    bind (wings, [] (Phaser& p, double v) { p.wings = (int) v; });
    bind (size, [] (Phaser& p, double v) { p.size = v / 100.0; });
    bind (width, [this] (Phaser& p, double v) { p.steps[(size_t) step].width = v / 100.0; });
    bind (transition, [this] (Phaser& p, double v) { p.steps[(size_t) step].transition = v / 100.0; });
    beats.onChange = [this] { if (const int i = beats.getSelectedId(); i > 0 && ! filling) change ([i] (Phaser& p) { p.beats = lengths[(size_t) i - 1]; }); };
    drive.onChange = [this] { if (! filling) change ([this] (Phaser& p) { p.drive = (Drive) (drive.getSelectedId() - 1); }); };
    direction.onChange = [this] { if (! filling) change ([this] (Phaser& p) { p.direction = (Direction) (direction.getSelectedId() - 1); }); };
    curve.onChange = [this] { if (! filling) change ([this] (Phaser& p) { p.curve = (Curve) (curve.getSelectedId() - 1); }); };
    solo.onClick = [this] { change ([this] (Phaser& p) { p.solo = solo.getToggleState(); }); };
    relative.onClick = [this]
    {
        change ([this] (Phaser& p)
        {
            p.relative = relative.getToggleState();
            for (auto& s : p.steps)                 // gleiche Form in der anderen Zählweise
                for (const int q : { 8, 9 })
                    if (const auto v = s.values.find (q); v != s.values.end()) v->second = p.relative ? (v->second - 0.5) * 2.0 : v->second * 0.5 + 0.5;
        });
    };
    name.onReturnKey = [this] { if (name.getText().trim().isNotEmpty() && name.getText().trim() != shown.name) change ([this] (Phaser& p) { p.name = name.getText().trim(); }); };
    name.onFocusLost = name.onReturnKey;

    toggle.onClick = [this] { light.applyPhaser (index); };
    copy.onClick = [this]
    {
        const int to = light.freePhaser();
        if (to < 0) return message.setText ("Kein freier Platz mehr.", juce::dontSendNotification);
        auto p = light.getPhaser (index);
        p.name = p.name.substring (0, 33) + " Kopie";
        light.setPhaser (to, p, true);
        show (to);
    };
    original.setTooltip (T8 ("Stellt den mitgelieferten Effekt dieses Platzes wieder her"));
    original.onClick = [this]
    {
        if (index >= (int) phaserTemplates().size()) return;
        question = ask (*this, "Vorgabe", "Platz " + juce::String (index + 1) + T8 (" auf den mitgelieferten Effekt \"") + phaserTemplates()[(size_t) index].name + T8 ("\" zurücksetzen?"), T8 ("Zurücksetzen"),
                        [this, i = index] { light.setPhaser (i, phaserTemplates()[(size_t) i], true); show (i); });
    };
    erase.onClick = [this]
    {
        question = ask (*this, "Effekt leeren", shown.name + T8 (" löschen? Cues und Presets, die ihn benutzen, zeigen dann ein Standbild."), T8 ("Löschen"), [this, i = index] { light.clearPhaser (i); show (i); });
    };
    editor.onSelect = [this] (int s) { step = s; fill(); };
    editor.onChange = [this] (const std::function<void (Phaser&)>& edit, bool final) { change (edit, final); };
    addStep.setTooltip (T8 ("Schritt anhängen"));
    addStep.onClick = [this]
    {
        step = juce::jmin (31, (int) shown.steps.size());
        change ([] (Phaser& p)
        {
            if (p.isEmpty()) p.steps.push_back ({ { { 0, 1.0 } } });        // leerer Platz: mit dem Dimmer beginnen
            else if (p.steps.size() < 32) p.steps.push_back (p.steps.back());
        });
    };
    removeStep.setTooltip ("Diesen Schritt entfernen");
    removeStep.onClick = [this] { if (shown.steps.size() > 1) change ([this] (Phaser& p) { p.steps.erase (p.steps.begin() + step); }); };
    take.onClick = [this]
    {
        PhaserStep s;
        if (! shown.isEmpty()) s = shown.steps[(size_t) step];
        const auto r = light.takeStep (s, ! shown.isEmpty() && shown.relative);
        message.setText (r.getErrorMessage(), juce::dontSendNotification);
        if (r.wasOk()) change ([this, &s] (Phaser& p)
        {
            if (p.isEmpty()) { p.relative = false; p.steps.push_back (s); }
            else p.steps[(size_t) step] = s;
        });
    };
    addValue.onChange = [this]
    {
        const int q = addValue.getSelectedId() - 1;
        if (q < 0 || filling) return;
        change ([this, q] (Phaser& p)
        {
            if (p.isEmpty()) p.steps.push_back ({});
            for (auto& s : p.steps) s.values.try_emplace (q, 0.0);
            p.steps[(size_t) juce::jmin (step, (int) p.steps.size() - 1)].values[q] = 1.0;
        });
    };
    prepareHint (message);
    viewport.setViewedComponent (&valueList, false);
    viewport.setScrollBarsShown (true, false);
    captions = { { &name, "Name" }, { &drive, "Folgt" }, { &soundGain, "Empfindl." }, { &soundFall, "Abklingen" }, { &beats, "Dauer" }, { &spread, "Phase" }, { &direction, "Richtung" }, { &curve, "Kurve" }, { &groups, "Gruppen" }, { &blocks, "Blöcke" }, { &wings, "Flügel" }, { &size, "Ausschlag" },
                 { &width, "Breite" }, { &transition, "Übergang" } };
    for (auto* c : std::initializer_list<juce::Component*> { &follow, &tap, &bpm, &speed, &songs, &list, &toggle, &copy, &original, &erase, preview.get(), &editor, &addStep, &removeStep, &take, &width, &transition, &viewport, &addValue,
                                                             &name, &beats, &direction, &curve, &spread, &groups, &blocks, &wings, &size, &solo, &relative, &message, &drive, &soundGain, &soundFall }) addAndMakeVisible (c);
    light.addChangeListener (this);
    show (0);
    startTimerHz (30);
}

PhaserPage::~PhaserPage()
{
    name.onFocusLost = nullptr;
    light.removeChangeListener (this);
}

void PhaserPage::timerCallback()
{
    if (! isShowing()) return;
    preview->repaint();
    const auto now = light.moment().beat;
    if (shown.isEmpty()) editor.setPlayhead (-1.0);
    else if (shown.drive != Drive::beat) editor.setPlayhead (now.sound[(size_t) shown.drive - 1]);
    else
    {
        double pos = now.beats / shown.beats;
        pos -= std::floor (pos);
        editor.setPlayhead (shown.direction != Direction::bounce ? pos : pos < 0.5 ? 2.0 * pos : 2.0 - 2.0 * pos);
    }
    repaint (bpmArea);
    if (shown.drive != Drive::beat) repaint (levelArea);
}

void PhaserPage::changeListenerCallback (juce::ChangeBroadcaster*)
{
    toggle.setToggleState (light.isPhaserOn (index), juce::dontSendNotification);
    if (! (light.getPhaser (index) == shown)) fill();
    list.repaint();
}

void PhaserPage::change (const std::function<void (Phaser&)>& edit, bool final)
{
    auto p = light.getPhaser (index);
    if (p.isEmpty() && shown.isEmpty()) p = {};
    edit (p);
    if (p.isEmpty()) return;
    light.setPhaser (index, std::move (p), final);
    fill();
}

void PhaserPage::show (int i)
{
    if (name.hasKeyboardFocus (true)) name.onReturnKey();       // angefangener Name gehört noch zum bisherigen
    index = juce::jlimit (0, numLightPhasers - 1, i);
    step = 0;
    message.setText ({}, juce::dontSendNotification);
    list.selectRow (index);
    name.setText (light.getPhaser (index).name, false);
    fill();
    changeListenerCallback (nullptr);
}

void PhaserPage::fill()
{
    const juce::ScopedValueSetter<bool> guard (filling, true);
    const bool newRows = shown.parameters() != light.getPhaser (index).parameters() || shown.relative != light.getPhaser (index).relative;
    shown = light.getPhaser (index);
    const bool used = ! shown.isEmpty();
    preview->set (shown);
    if (! name.hasKeyboardFocus (true)) name.setText (shown.name, false);
    const auto length = std::find_if (lengths.begin(), lengths.end(), [this] (double v) { return std::abs (v - shown.beats) < 0.001; });
    beats.setTextWhenNothingSelected (juce::String (shown.beats, 2) + T8 (" Schläge"));
    beats.setSelectedId (length != lengths.end() ? (int) (length - lengths.begin()) + 1 : 0, juce::dontSendNotification);
    drive.setSelectedId ((int) shown.drive + 1, juce::dontSendNotification);
    direction.setSelectedId ((int) shown.direction + 1, juce::dontSendNotification);
    curve.setSelectedId ((int) shown.curve + 1, juce::dontSendNotification);
    spread.setValue (shown.spread * 360.0, juce::dontSendNotification);
    groups.setValue (shown.groups, juce::dontSendNotification);
    blocks.setValue (shown.blocks, juce::dontSendNotification);
    wings.setValue (shown.wings, juce::dontSendNotification);
    size.setValue (shown.size * 100.0, juce::dontSendNotification);
    solo.setToggleState (shown.solo, juce::dontSendNotification);
    relative.setToggleState (shown.relative, juce::dontSendNotification);
    const auto parameters = shown.parameters();
    const bool moves = std::find (parameters.begin(), parameters.end(), 8) != parameters.end() || std::find (parameters.begin(), parameters.end(), 9) != parameters.end();
    for (auto* c : std::initializer_list<juce::Component*> { &toggle, &copy, &erase, &name, &beats, &direction, &curve, &spread, &groups, &blocks, &wings, &solo, &width, &transition }) c->setEnabled (used);
    const bool bySound = shown.drive != Drive::beat;
    drive.setEnabled (used);
    beats.setEnabled (used && ! bySound);
    solo.setEnabled (used && ! bySound);
    width.setEnabled (used && ! bySound);
    for (auto* c : { &soundGain, &soundFall }) c->setEnabled (used && bySound);
    size.setEnabled (used && moves && shown.relative);
    relative.setEnabled (used && moves);
    original.setEnabled (index < (int) phaserTemplates().size() && ! phaserTemplates()[(size_t) index].isEmpty());

    step = juce::jlimit (0, juce::jmax (0, (int) shown.steps.size() - 1), step);
    editor.set (shown, step);
    while (stepButtons.size() > (int) shown.steps.size()) stepButtons.removeLast();
    while (stepButtons.size() < (int) shown.steps.size())
    {
        const int i = stepButtons.size();
        auto* b = stepButtons.add (new juce::TextButton (juce::String (i + 1)));
        b->setColour (juce::TextButton::buttonOnColourId, colours::accent);
        b->onClick = [this, i] { step = i; fill(); };
        addAndMakeVisible (b);
    }
    for (int i = 0; i < stepButtons.size(); ++i) stepButtons[i]->setToggleState (i == step, juce::dontSendNotification);
    addStep.setEnabled (shown.steps.size() < 32);
    removeStep.setEnabled (shown.steps.size() > 1);

    if (newRows || values.size() != (int) parameters.size())
    {
        values.clear();
        for (const int q : parameters) valueList.addAndMakeVisible (values.add (new ValueRow (*this, q)));
        addValue.clear (juce::dontSendNotification);
        for (int q = 0; q < (int) lightParameters.size(); ++q)
            if (std::find (parameters.begin(), parameters.end(), q) == parameters.end()) addValue.addItem (T8 (lightParameters[(size_t) q].name), q + 1);
    }
    addValue.setSelectedId (0, juce::dontSendNotification);
    if (used)
    {
        const auto& s = shown.steps[(size_t) step];
        width.setValue (s.width * 100.0, juce::dontSendNotification);
        transition.setValue (s.transition * 100.0, juce::dontSendNotification);
        for (auto* v : values) v->slider.setValue (s.values.at (v->parameter) * 100.0, juce::dontSendNotification);
    }
    resized();
    repaint();
}

void PhaserPage::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    const auto& p = light.getPhaser (row);
    if (selected) g.fillAll (colours::accent.withAlpha (0.3f));
    g.setFont (uiFont (13.0f));
    g.setColour (colours::dimText);
    g.drawText (juce::String (row + 1), 4, 0, 22, h, juce::Justification::centredRight);
    g.setColour (p.isEmpty() ? colours::dimText : light.isPhaserOn (row) ? colours::accent : colours::text);
    g.drawText (p.isEmpty() ? juce::String ("leer") : p.name, 32, 0, w - 36, h, juce::Justification::centredLeft, true);
}

void PhaserPage::resized()
{
    auto area = getLocalBounds().reduced (10);
    auto r = area.removeFromTop (rowHeight);
    const auto put = [] (juce::Rectangle<int>& row, juce::Component& c, int w) { c.setBounds (row.removeFromLeft (w)); row.removeFromLeft (gap); };
    put (r, follow, 150); put (r, tap, 60); put (r, bpm, 180);
    bpmArea = r.removeFromLeft (150);
    put (r, speed, 120); put (r, songs, 140);
    area.removeFromTop (10);

    auto left = area.removeFromLeft (190);
    area.removeFromLeft (14);
    r = left.removeFromBottom (rowHeight);
    const int third = (r.getWidth() - 2 * 4) / 3;
    copy.setBounds (r.removeFromLeft (third)); r.removeFromLeft (4);
    original.setBounds (r.removeFromLeft (third)); r.removeFromLeft (4);
    erase.setBounds (r);
    left.removeFromBottom (4);
    toggle.setBounds (left.removeFromBottom (rowHeight + 4));
    left.removeFromBottom (gap);
    list.setBounds (left);

    auto right = area.removeFromRight (juce::jmax (330, area.getWidth() * 2 / 5));
    area.removeFromRight (14);
    const auto line = [&right] { auto l = right.removeFromTop (rowHeight); right.removeFromTop (gap + 2); return l.withTrimmedLeft (80); };
    for (auto* c : std::initializer_list<juce::Component*> { &name, &drive, &beats, &soundGain, &soundFall, &spread, &direction, &curve, &groups, &blocks, &wings, &solo, &relative, &size }) c->setBounds (line());
    levelArea = drive.getBounds().removeFromRight (70);
    drive.setBounds (drive.getBounds().withTrimmedRight (78));

    message.setBounds (area.removeFromBottom (18));
    preview->setBounds (area.removeFromTop (juce::jlimit (64, 120, area.getHeight() / 7)));
    area.removeFromTop (gap);
    editor.setBounds (area.removeFromTop (juce::jlimit (150, 340, area.getHeight() * 2 / 5)));
    area.removeFromTop (gap);
    stepTitle = area.removeFromTop (18);
    r = area.removeFromTop (rowHeight);
    const int buttons = stepButtons.size() + 2, w = juce::jlimit (12, 34, r.getWidth() / juce::jmax (1, buttons));
    for (auto* b : stepButtons) b->setBounds (r.removeFromLeft (w).reduced (1, 0));
    addStep.setBounds (r.removeFromLeft (w).reduced (1, 0));
    removeStep.setBounds (r.removeFromLeft (w).reduced (1, 0));
    area.removeFromTop (gap);
    width.setBounds (area.removeFromTop (rowHeight).withTrimmedLeft (80));
    transition.setBounds (area.removeFromTop (rowHeight).withTrimmedLeft (80));
    area.removeFromTop (gap);
    r = area.removeFromBottom (rowHeight);
    take.setBounds (r.removeFromLeft ((r.getWidth() - gap) / 2)); r.removeFromLeft (gap);
    addValue.setBounds (r);
    area.removeFromBottom (gap);
    valueTitle = area.removeFromTop (18);
    viewport.setBounds (area);
    valueList.setSize (area.getWidth() - viewport.getScrollBarThickness(), juce::jmax (1, values.size() * 26));
    for (int i = 0; i < values.size(); ++i) values[i]->setBounds (0, i * 26, valueList.getWidth(), 26);
}

void PhaserPage::paint (juce::Graphics& g)
{
    const auto now = light.moment().beat;
    g.setColour (colours::text);
    g.setFont (uiFont (13.0f, true));
    g.drawText (juce::String (light.getTempo().getBpm(), 1) + " BPM", bpmArea.withTrimmedLeft (22), juce::Justification::centredLeft);
    const auto phase = (float) (now.beats - std::floor (now.beats));
    g.setColour (colours::accent.withAlpha (1.0f - 0.85f * phase));
    g.fillEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ (float) bpmArea.getX() + 9.0f, (float) bpmArea.getCentreY() }));
    if (shown.drive != Drive::beat)
    {
        auto bar = levelArea.toFloat().reduced (0.0f, 8.0f);
        g.setColour (colours::sunken);
        g.fillRoundedRectangle (bar, 3.0f);
        g.setColour (colours::accent);
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * (float) now.sound[(size_t) shown.drive - 1]), 3.0f);
    }
    g.setColour (colours::text);
    g.drawText ("SCHRITTE", stepTitle, juce::Justification::centredLeft);
    g.drawText (shown.isEmpty() ? juce::String ("WERTE") : "WERTE IN SCHRITT " + juce::String (step + 1), valueTitle, juce::Justification::centredLeft);
    g.setFont (uiFont (13.0f));
    g.setColour (colours::dimText);
    for (auto& [c, text] : captions) g.drawText (T8 (text), c->getX() - 80, c->getY(), 76, c->getHeight(), juce::Justification::centredLeft, true);
}
}
