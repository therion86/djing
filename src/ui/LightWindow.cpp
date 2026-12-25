#include "LightWindow.h"
#include "LightShowPage.h"
#include "LightUi.h"
#include "LayoutPage.h"
#include "MacroPage.h"
#include "PhaserPage.h"
#include "core/ControlCatalog.h"

namespace dj
{
using namespace light;
using namespace lightui;
namespace
{
/** Fläche zum Ziehen, die zwei oder drei Bedienwerte zugleich setzt. */
struct Pad : juce::Component
{
    Pad (ControlRegistry& r, std::initializer_list<const char*> ids)
    {
        for (auto* id : ids)
        {
            controls.push_back (&r.get (juce::String ("light.sel.") + id));
            subscriptions.push_back (r.subscribe (controls.back()->spec.id, [this] (double) { repaint(); }));
        }
    }
    virtual void pick (juce::Point<double>) = 0;
    void mouseDown (const juce::MouseEvent& e) override { mouseDrag (e); }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! isEnabled() || e.mods.isPopupMenu()) return;
        const auto a = getLocalBounds().toDouble().reduced (1.0);
        pick ({ juce::jlimit (0.0, 1.0, (e.position.x - a.getX()) / a.getWidth()), juce::jlimit (0.0, 1.0, (e.position.y - a.getY()) / a.getHeight()) });
    }
    void drawMarker (juce::Graphics& g, double x, double y, juce::Colour c)
    {
        const auto a = getLocalBounds().toFloat().reduced (1.0f);
        const auto dot = juce::Rectangle<float> (12.0f, 12.0f).withCentre ({ a.getX() + (float) x * a.getWidth(), a.getY() + (float) y * a.getHeight() });
        g.setColour (juce::Colours::black);
        g.drawEllipse (dot, 4.0f);
        g.setColour (c);
        g.drawEllipse (dot, 2.0f);
    }
    std::vector<Control*> controls;
    std::vector<ControlRegistry::Subscription> subscriptions;
};

struct ColourPad : Pad
{
    explicit ColourPad (ControlRegistry& r) : Pad (r, { "red", "green", "blue" }) { setName ("Farbe"); }
    void resized() override
    {
        image = juce::Image (juce::Image::RGB, juce::jmax (1, getWidth() / 2), juce::jmax (1, getHeight() / 2), false);
        const juce::Image::BitmapData pixels (image, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < image.getHeight(); ++y)
            for (int x = 0; x < image.getWidth(); ++x)
                pixels.setPixelColour (x, y, juce::Colour::fromHSV ((float) x / (float) image.getWidth(), 1.0f - (float) y / (float) image.getHeight(), 1.0f, 1.0f));
    }
    void pick (juce::Point<double> p) override
    {
        const auto c = juce::Colour::fromHSV ((float) juce::jmin (0.999, p.x), 1.0f - (float) p.y, 1.0f, 1.0f);
        controls[0]->set (c.getFloatRed());
        controls[1]->set (c.getFloatGreen());
        controls[2]->set (c.getFloatBlue());
    }
    void paint (juce::Graphics& g) override
    {
        g.setOpacity (isEnabled() ? 1.0f : 0.15f);
        g.drawImage (image, getLocalBounds().toFloat());
        g.setColour (colours::outline);
        g.drawRect (getLocalBounds());
        const auto c = juce::Colour::fromFloatRGBA ((float) controls[0]->get(), (float) controls[1]->get(), (float) controls[2]->get(), 1.0f);
        if (isEnabled() && c.getBrightness() > 0.0f) drawMarker (g, c.getHue(), 1.0 - c.getSaturation(), juce::Colours::white);
    }
    void enablementChanged() override { repaint(); }
    juce::Image image;
};

struct PositionPad : Pad
{
    explicit PositionPad (ControlRegistry& r) : Pad (r, { "pan", "tilt" }) { setName ("Position"); }
    void pick (juce::Point<double> p) override { controls[0]->set (p.x); controls[1]->set (1.0 - p.y); }
    void mouseDoubleClick (const juce::MouseEvent&) override { if (isEnabled()) pick ({ 0.5, 0.5 }); }
    void paint (juce::Graphics& g) override
    {
        const auto a = getLocalBounds();
        g.fillAll (colours::sunken);
        g.setColour (colours::outline);
        g.drawRect (a);
        g.drawVerticalLine (a.getCentreX(), 0.0f, (float) a.getBottom());
        g.drawHorizontalLine (a.getCentreY(), 0.0f, (float) a.getRight());
        if (isEnabled()) drawMarker (g, controls[0]->get(), 1.0 - controls[1]->get(), colours::accent);
        else             drawEmptyHint (g, a, T8 ("kein Pan/Tilt"));
    }
    void enablementChanged() override { repaint(); }
};

/** Alle Kanäle der ersten ausgewählten Lampe als Regler. */
struct ChannelList : juce::Component
{
    explicit ChannelList (LightManager& m) : light (m) {}
    void refresh()
    {
        const auto* f = light.first();
        const auto now = f != nullptr ? f->mode : nullptr;
        if (now != mode)
        {
            mode = now;
            sliders.clear();
            for (size_t i = 0; mode != nullptr && i < mode->channels.size(); ++i)
            {
                auto& s = *sliders.emplace_back (std::make_unique<juce::Slider> (juce::Slider::LinearHorizontal, juce::Slider::NoTextBox));
                s.setRange (0.0, (double) mode->channels[i].maximum(), 1.0);
                s.setDoubleClickReturnValue (true, (double) mode->channels[i].open);
                s.setColour (juce::Slider::thumbColourId, colours::accent);
                s.setWantsKeyboardFocus (false);
                s.onValueChange = [this, i, &s] { light.setChannel ((int) i, (juce::uint32) s.getValue()); };
                addAndMakeVisible (s);
            }
            setSize (getWidth(), juce::jmax (1, (int) sliders.size() * 24));
            resized();
        }
        for (size_t i = 0; f != nullptr && i < sliders.size() && i < f->values.size(); ++i)
            sliders[i]->setValue ((double) f->values[i], juce::dontSendNotification);
        repaint();
    }
    void resized() override
    {
        for (size_t i = 0; i < sliders.size(); ++i) sliders[i]->setBounds (190, (int) i * 24, juce::jmax (40, getWidth() - 270), 24);
    }
    void paint (juce::Graphics& g) override
    {
        const auto* f = light.first();
        if (f == nullptr || mode == nullptr) return;
        g.setFont (uiFont (13.0f));
        for (size_t i = 0; i < sliders.size() && i < f->values.size(); ++i)
        {
            const auto& c = mode->channels[i];
            const int y = (int) i * 24;
            g.setColour (colours::dimText);
            g.drawText (juce::String (f->address + c.offsets[0] - 1), 4, y, 34, 24, juce::Justification::centredLeft);
            g.setColour (colours::text);
            g.drawText (c.name, 42, y, 144, 24, juce::Justification::centredLeft, true);
            juce::StringArray bytes;
            for (size_t b = 0; b < c.offsets.size(); ++b) bytes.add (juce::String ((f->values[i] >> (8 * (c.offsets.size() - 1 - b))) & 0xff));
            g.setColour (colours::dimText);
            g.drawText (bytes.joinIntoString ("."), getWidth() - 78, y, 74, 24, juce::Justification::centredRight);
        }
    }
    LightManager& light;
    std::shared_ptr<const Mode> mode;
    std::vector<std::unique_ptr<juce::Slider>> sliders;
};

//==============================================================================
struct ControlPage : juce::Component, juce::TableListBoxModel, juce::ChangeListener
{
    ControlPage (ControlRegistry& r, LightManager& m)
        : light (m), all (r, "light.all", "Alle", colours::accent), previous (r, "light.prev", "<", colours::accent), next (r, "light.next", ">", colours::accent),
          highlight (r, "light.highlight", "Finden", colours::warning), reset (r, "light.reset", T8 ("Loslassen"), colours::accent), colour (r), position (r), channels (m)
    {
        auto& h = table.getHeader();
        const auto fixed = juce::TableHeaderComponent::visible | juce::TableHeaderComponent::resizable;
        h.addColumn ("Name", 1, 150, 60, -1, fixed);
        h.addColumn ("Lampe", 2, 190, 60, -1, fixed);
        h.addColumn ("Univ.", 3, 44, 40, 80, fixed);
        h.addColumn ("Adresse", 4, 70, 50, 120, fixed);
        h.addColumn ("Hinweis", 5, 150, 40, -1, fixed);
        h.setStretchToFitActive (true);
        table.setModel (this);
        table.setRowHeight (24);
        table.setMultipleSelectionEnabled (true);

        prepare (name, "Name", 60);
        prepare (count, "1", 3, "0123456789");
        prepare (universe, "auto", 2, "0123456789");
        prepare (address, "auto", 3, "0123456789");
        type.setTextWhenNothingSelected (T8 ("Lampe wählen"));
        type.onChange = [this] { fillModes ({}); };
        const auto values = [this] (auto&& use)
        {
            const int i = type.getSelectedId() - 1;
            const auto key = juce::isPositiveAndBelow (i, keys.size()) ? keys[i] : juce::String();
            const auto r2 = use (key, mode.getText(), name.getText(), universe.getText().getIntValue(), address.getText().getIntValue());
            message.setText (r2.getErrorMessage(), juce::dontSendNotification);
        };
        addButton.onClick = [this, values] { values ([this] (auto& k, const auto& mo, const auto& n, int u, int a)
        {
            // Die Felder zeigen noch den Platz der gewählten Lampe: Eine weitere kommt dann auf den nächsten freien.
            const auto* f = light.first();
            const bool own = f != nullptr && f->universe == u && f->address == a;
            return light.add (k, mo, n, juce::jmax (1, count.getText().getIntValue()), a > 0 && ! own ? juce::jmax (1, u) : 0, own ? 0 : a);
        }); };
        changeButton.onClick = [this, values] { values ([this] (auto& k, const auto& mo, const auto& n, int u, int a) { return light.changeSelected (k, mo, light.getSelection().size() > 1 && n == shownName ? juce::String() : n, a > 0 ? juce::jmax (1, u) : 0, a); }); };
        changeButton.setTooltip (T8 ("Ändert die ausgewählten Lampen. Mehrere erhalten fortlaufende Adressen."));
        removeButton.onClick = [this]
        {
            const int n = (int) light.getSelection().size();
            if (n == 0) return;
            question = ask (*this, "Lampen entfernen", juce::String (n) + (n == 1 ? " Lampe" : " Lampen") + T8 (" aus dem Patch entfernen? Sie verschwinden auch aus Gruppen, Presets und Cues."), "Entfernen", [this] { light.removeSelected(); });
        };
        invertPan.onClick = [this] { light.setInverted (true, invertPan.getToggleState()); };
        invertTilt.onClick = [this] { light.setInverted (false, invertTilt.getToggleState()); };
        prepareHint (message);

        for (auto* c : std::initializer_list<juce::Component*> { &table, &type, &mode, &name, &count, &universe, &address, &addButton, &changeButton, &removeButton, &invertPan, &invertTilt, &message,
                                                                 &all, &previous, &next, &highlight, &reset, &colour, &position, &viewport })
            addAndMakeVisible (c);
        for (int p = 0; p < (int) lightParameters.size(); ++p)
            addAndMakeVisible (*knobs.emplace_back (std::make_unique<BoundSlider> (r, lightParameterId (p), T8 (lightParameters[(size_t) p].label), colours::accent, BoundSlider::Style::knob)));
        viewport.setViewedComponent (&channels, false);
        viewport.setScrollBarsShown (true, false);
        light.addChangeListener (this);
        fillTypes();
        refresh (true);
    }
    ~ControlPage() override { light.removeChangeListener (this); }

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh (false); }

    void fillTypes()
    {
        juce::StringArray now, titles;
        for (auto& t : light.getTypes()) { now.add (t->key); titles.add (t->title()); }
        if (now == keys && titles == shownTitles) return;
        const auto selected = juce::isPositiveAndBelow (type.getSelectedId() - 1, keys.size()) ? keys[type.getSelectedId() - 1] : juce::String();
        keys = now;
        shownTitles = titles;
        type.clear (juce::dontSendNotification);
        for (int i = 0; i < titles.size(); ++i) type.addItem (titles[i], i + 1);
        type.setSelectedId (keys.indexOf (selected) + 1, juce::dontSendNotification);
        fillModes (mode.getText());
    }

    void fillModes (const juce::String& wanted)
    {
        mode.clear (juce::dontSendNotification);
        const int i = type.getSelectedId() - 1;
        const auto t = juce::isPositiveAndBelow (i, keys.size()) ? light.findType (keys[i]) : nullptr;
        if (t == nullptr) return;
        for (int k = 0; k < (int) t->modes.size(); ++k)
        {
            mode.addItem (t->modes[(size_t) k]->name, k + 1);
            if (k == 0 || t->modes[(size_t) k]->name == wanted) mode.setSelectedId (k + 1, juce::dontSendNotification);
        }
    }

    void refresh (bool force)
    {
        const juce::ScopedValueSetter<bool> guard (refreshing, true);
        fillTypes();
        table.updateContent();
        juce::SparseSet<int> rows;
        const auto& list = light.getFixtures();
        for (int i = 0; i < (int) list.size(); ++i)
            if (light.isSelected (list[(size_t) i].id)) rows.addRange ({ i, i + 1 });
        if (rows != table.getSelectedRows()) table.setSelectedRows (rows, juce::dontSendNotification);
        table.repaint();

        const auto* f = light.first();
        if (force || light.getSelection() != shownSelection)
        {
            shownSelection = light.getSelection();
            if (f != nullptr)
            {
                shownName = f->name;
                name.setText (f->name, false);
                universe.setText (shownSelection.size() == 1 ? juce::String (f->universe) : juce::String(), false);
                address.setText (shownSelection.size() == 1 ? juce::String (f->address) : juce::String(), false);
                type.setSelectedId (keys.indexOf (f->typeKey) + 1, juce::dontSendNotification);
                fillModes (f->modeName);
            }
            message.setText ({}, juce::dontSendNotification);
        }
        invertPan.setToggleState (f != nullptr && f->invertPan, juce::dontSendNotification);
        invertTilt.setToggleState (f != nullptr && f->invertTilt, juce::dontSendNotification);
        for (auto* c : std::initializer_list<juce::Component*> { &changeButton, &removeButton, &invertPan, &invertTilt }) c->setEnabled (f != nullptr);
        for (int p = 0; p < (int) knobs.size(); ++p)
        {
            const bool on = light.selectionSupports (p);
            knobs[(size_t) p]->setEnabled (on);
            knobs[(size_t) p]->setAlpha (on ? 1.0f : 0.3f);
        }
        colour.setEnabled (light.selectionSupports (2) && light.selectionSupports (3) && light.selectionSupports (4));
        position.setEnabled (light.selectionSupports (8) || light.selectionSupports (9));
        channels.refresh();
        repaint (hintArea);
    }

    int getNumRows() override { return (int) light.getFixtures().size(); }
    void selectedRowsChanged (int) override
    {
        if (refreshing) return;
        std::vector<int> ids;
        const auto rows = table.getSelectedRows();
        for (int i = 0; i < rows.size(); ++i)
            if (juce::isPositiveAndBelow (rows[i], getNumRows())) ids.push_back (light.getFixtures()[(size_t) rows[i]].id);
        light.select (ids);
    }
    void deleteKeyPressed (int) override { removeButton.triggerClick(); }
    void paintRowBackground (juce::Graphics& g, int row, int, int, bool selected) override
    {
        g.fillAll (selected ? colours::accent.withAlpha (0.3f) : row % 2 != 0 ? colours::panel : colours::sunken);
    }
    void paintCell (juce::Graphics& g, int row, int column, int w, int h, bool) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows())) return;
        const auto& f = light.getFixtures()[(size_t) row];
        g.setColour (column == 5 ? colours::warning : column == 1 ? colours::text : colours::dimText);
        g.setFont (uiFont (13.0f));
        g.drawText (cellText (f, column), 5, 0, w - 8, h, juce::Justification::centredLeft, true);
    }
    juce::String getCellTooltip (int row, int column) override
    {
        return juce::isPositiveAndBelow (row, getNumRows()) ? cellText (light.getFixtures()[(size_t) row], column) : juce::String();
    }
    juce::String cellText (const Fixture& f, int column) const
    {
        switch (column)
        {
            case 1: return f.name;
            case 2: { const auto t = light.findType (f.typeKey); return (t != nullptr ? t->title() : "?") + ", " + f.modeName; }
            case 3: return juce::String (f.universe);
            case 4: return juce::String (f.address) + (f.lastAddress() > f.address ? T8 ("–") + juce::String (f.lastAddress()) : juce::String());
            default: return light.getProblem (f);
        }
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10);
        auto left = area.removeFromLeft (area.getWidth() * 52 / 100);
        area.removeFromLeft (12);

        message.setBounds (left.removeFromBottom (22));
        const auto row = [&left] { auto r = left.removeFromBottom (rowHeight); left.removeFromBottom (gap); return r; };
        const auto take = [] (juce::Rectangle<int>& r, juce::Component& c, int w) { c.setBounds (r.removeFromLeft (w)); r.removeFromLeft (gap); };
        auto r = row();
        take (r, addButton, 110); take (r, changeButton, 110); take (r, removeButton, 100); take (r, invertPan, 95); take (r, invertTilt, 95);
        r = row();
        const int numbers = 62;
        address.setBounds (r.removeFromRight (numbers)); r.removeFromRight (gap);
        universe.setBounds (r.removeFromRight (numbers)); r.removeFromRight (gap);
        count.setBounds (r.removeFromRight (numbers)); r.removeFromRight (gap);
        name.setBounds (r);
        labels = left.removeFromBottom (16);
        r = row();
        mode.setBounds (r.removeFromRight (r.getWidth() * 2 / 5)); r.removeFromRight (gap);
        type.setBounds (r);
        r = row();
        take (r, all, 60); take (r, previous, 40); take (r, next, 40); take (r, highlight, 80); take (r, reset, 120);
        table.setBounds (left);

        auto pads = area.removeFromTop (juce::jlimit (110, 190, area.getHeight() / 4));
        position.setBounds (pads.removeFromRight (pads.getHeight()));
        pads.removeFromRight (gap);
        colour.setBounds (pads);
        area.removeFromTop (gap);
        for (int y = 0; y < 3; ++y)
        {
            auto line = area.removeFromTop (62);
            const int w = line.getWidth() / 6;
            for (int x = 0; x < 6; ++x) knobs[(size_t) (y * 6 + x)]->setBounds (line.removeFromLeft (w).reduced (2, 1));
        }
        hintArea = area.removeFromTop (24);
        viewport.setBounds (area);
        channels.setSize (area.getWidth() - viewport.getScrollBarThickness(), juce::jmax (1, channels.getHeight()));
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (colours::dimText);
        g.setFont (uiFont (12.0f));
        for (auto [c, text] : { std::pair<juce::Component*, const char*> { &name, "Name" }, { &count, "Anzahl" }, { &universe, "Universum" }, { &address, "Adresse" } })
            g.drawText (text, c->getX() + 2, labels.getY(), juce::jmax (60, c->getWidth()), 16, juce::Justification::centredLeft);
        const auto n = light.getSelection().size();
        const auto* f = light.first();
        g.setFont (uiFont (13.0f, true));
        g.drawText (f == nullptr ? T8 ("Keine Lampe ausgewählt") : T8 ("Kanäle: ") + f->name + (n > 1 ? T8 (" und ") + juce::String (n - 1) + " weitere" : juce::String()), hintArea, juce::Justification::centredLeft, true);
    }

    LightManager& light;
    juce::TableListBox table;
    juce::ComboBox type, mode;
    juce::TextEditor name, count, universe, address;
    juce::TextButton addButton { T8 ("Hinzufügen") }, changeButton { T8 ("Übernehmen") }, removeButton { "Entfernen" };
    juce::ToggleButton invertPan { "Pan umk." }, invertTilt { "Tilt umk." };
    juce::Label message;
    BoundButton all, previous, next, highlight, reset;
    ColourPad colour;
    PositionPad position;
    std::vector<std::unique_ptr<BoundSlider>> knobs;
    ChannelList channels;
    juce::Viewport viewport;
    juce::Rectangle<int> labels, hintArea;
    juce::StringArray keys, shownTitles;
    juce::String shownName;
    std::vector<int> shownSelection;
    juce::ScopedMessageBox question;
    bool refreshing = false;
};

//==============================================================================
/** Kanalliste eines eigenen Typs: je DMX-Adresse Funktion und Standardwert. */
struct SlotList : juce::Component
{
    struct Row
    {
        juce::ComboBox function;
        juce::Slider standard { juce::Slider::IncDecButtons, juce::Slider::TextBoxLeft };
        juce::TextButton insert { "+" }, remove { "x" };
    };
    void setSlots (std::vector<Slot> s, bool canEdit)
    {
        slots = std::move (s);
        editable = canEdit;
        rebuild();
    }
    void rebuild()
    {
        rows.clear();
        for (size_t i = 0; i < slots.size(); ++i)
        {
            auto& r = *rows.emplace_back (std::make_unique<Row>());
            const auto& list = slotFunctions();
            for (int k = 0; k < (int) list.size(); ++k)
            {
                r.function.addItem (T8 (list[(size_t) k].label), k + 1);
                if (slots[i].function == list[(size_t) k].key) r.function.setSelectedId (k + 1, juce::dontSendNotification);
            }
            r.standard.setRange (0.0, 255.0, 1.0);
            r.standard.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 46, 22);
            r.standard.setValue (slots[i].standard, juce::dontSendNotification);
            r.standard.setTooltip (T8 ("Wert in Ruhe. Bei Shutter / Strobe: der Wert, bei dem das Licht offen ist und nicht blitzt."));
            r.insert.setTooltip (T8 ("Kanal darunter einfügen"));
            r.remove.setTooltip ("Kanal entfernen");
            r.function.onChange = [this, i, &r] { slots[i].function = slotFunctions()[(size_t) juce::jmax (0, r.function.getSelectedId() - 1)].key; };
            r.standard.onValueChange = [this, i, &r] { slots[i].standard = (int) r.standard.getValue(); };
            // Verzögert, weil die Zeilen dabei neu entstehen.
            r.insert.onClick = [this, i] { later ([this, i] { if (i < slots.size() && slots.size() < 512) { slots.insert (slots.begin() + (std::ptrdiff_t) i + 1, Slot { "NoFeature" }); rebuild(); } }); };
            r.remove.onClick = [this, i] { later ([this, i] { if (i < slots.size() && slots.size() > 1) { slots.erase (slots.begin() + (std::ptrdiff_t) i); rebuild(); } }); };
            for (auto* c : std::initializer_list<juce::Component*> { &r.function, &r.standard, &r.insert, &r.remove })
            {
                addAndMakeVisible (c);
                c->setEnabled (editable);
            }
        }
        setSize (getWidth(), juce::jmax (1, (int) rows.size() * 30));
        resized();
        repaint();
    }
    void later (std::function<void()> f)
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<SlotList> (this), f] { if (safe != nullptr) f(); });
    }
    void resized() override
    {
        for (size_t i = 0; i < rows.size(); ++i)
        {
            auto r = juce::Rectangle<int> (0, (int) i * 30, getWidth(), 26).withTrimmedLeft (40);
            rows[i]->remove.setBounds (r.removeFromRight (28)); r.removeFromRight (4);
            rows[i]->insert.setBounds (r.removeFromRight (28)); r.removeFromRight (gap);
            rows[i]->standard.setBounds (r.removeFromRight (110)); r.removeFromRight (gap);
            rows[i]->function.setBounds (r);
        }
    }
    void paint (juce::Graphics& g) override
    {
        g.setColour (colours::dimText);
        g.setFont (uiFont (13.0f));
        for (int i = 0; i < (int) rows.size(); ++i) g.drawText (juce::String (i + 1), 4, i * 30, 32, 26, juce::Justification::centredLeft);
    }
    std::vector<Slot> slots;
    std::vector<std::unique_ptr<Row>> rows;
    bool editable = false;
};

//==============================================================================
/** Sucht in der Fixture-Bibliothek einer installierten grandMA2 onPC. Gelesen werden nur Dateinamen: "hersteller@lampe@modus.xmlp". */
struct MaBrowser : juce::Component, juce::ListBoxModel
{
    MaBrowser()
    {
        setName ("MA2-Bibliothek");
        prepare (search, T8 ("Hersteller, Lampe oder Modus, z. B. cameo auro"), 80);
        search.onTextChange = [this] { filter(); };
        search.onReturnKey = [this] { list.selectRow (0); };
        search.onEscapeKey = [this] { if (onClose) onClose(); };
        list.setModel (this);
        list.setRowHeight (24);
        list.setMultipleSelectionEnabled (true);
        take.onClick = [this] { if (onImport) onImport (chosen()); };
        close.onClick = [this] { if (onClose) onClose(); };
        for (auto* c : std::initializer_list<juce::Component*> { &search, &list, &take, &close }) addAndMakeVisible (c);
    }
    void open (const juce::File& f)
    {
        if (folder != f || files.isEmpty())
        {
            folder = f;
            files.clear();
            for (const auto& e : juce::RangedDirectoryIterator (folder, false, "*.xml;*.xmlp", juce::File::findFiles)) files.add (e.getFile().getFileName());
            files.sortNatural();
        }
        filter();
    }
    void filter()
    {
        juce::StringArray words;
        words.addTokens (search.getText().toLowerCase(), " ", {});
        words.removeEmptyStrings();
        hits.clearQuick();
        for (int i = 0; i < files.size(); ++i)
        {
            bool ok = true;
            for (auto& w : words) ok = ok && files[i].containsIgnoreCase (w);
            if (ok) hits.add (i);
        }
        list.deselectAllRows();
        list.updateContent();
        list.repaint();
        repaint();
    }
    juce::Array<juce::File> chosen() const
    {
        juce::Array<juce::File> result;
        const auto rows = list.getSelectedRows();
        for (int i = 0; i < rows.size() && i < 50; ++i)
            if (juce::isPositiveAndBelow (rows[i], hits.size())) result.add (folder.getChildFile (files[hits[rows[i]]]));
        return result;
    }
    int getNumRows() override { return hits.size(); }
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override { take.onClick(); }
    void returnKeyPressed (int) override { take.onClick(); }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, hits.size())) return;
        if (selected) g.fillAll (colours::accent.withAlpha (0.3f));
        juce::StringArray parts;
        parts.addTokens (files[hits[row]].upToLastOccurrenceOf (".", false, false).replaceCharacter ('_', ' '), "@", {});
        g.setFont (uiFont (13.0f));
        const int third = w / 3;
        for (int i = 0; i < 3 && i < parts.size(); ++i)
        {
            g.setColour (i == 1 ? colours::text : colours::dimText);
            g.drawText (parts[i], 8 + i * third, 0, third - 10, h, juce::Justification::centredLeft, true);
        }
    }
    void resized() override
    {
        auto area = getLocalBounds();
        auto r = area.removeFromBottom (rowHeight);
        area.removeFromBottom (gap);
        take.setBounds (r.removeFromLeft (130)); r.removeFromLeft (gap);
        close.setBounds (r.removeFromLeft (100));
        search.setBounds (area.removeFromTop (rowHeight));
        header = area.removeFromTop (28);
        list.setBounds (area);
    }
    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        g.setColour (colours::dimText);
        g.setFont (uiFont (13.0f));
        g.drawText (juce::String (hits.size()) + " von " + juce::String (files.size()) + " Dateien aus " + folder.getParentDirectory().getFileName() + T8 ("  ·  Doppelklick übernimmt, Strg wählt mehrere"), header, juce::Justification::centredLeft, true);
    }
    std::function<void (juce::Array<juce::File>)> onImport;
    std::function<void()> onClose;
    juce::TextEditor search;
    juce::ListBox list;
    juce::TextButton take { T8 ("Übernehmen") }, close { T8 ("Schließen") };
    juce::File folder;
    juce::StringArray files;
    juce::Array<int> hits;
    juce::Rectangle<int> header;
};

struct TypesPage : juce::Component, juce::ListBoxModel, juce::ChangeListener
{
    explicit TypesPage (LightManager& m) : light (m)
    {
        list.setModel (this);
        list.setRowHeight (24);
        prepare (manufacturer, "Hersteller", 60);
        prepare (name, "Name der Lampe", 60);
        prepare (mode, T8 ("Modus, z. B. 8 Kanäle"), 60);
        info.setMultiLine (true);
        info.setReadOnly (true);
        info.setFont (uiFont (13.0f));
        prepareHint (message);
        viewport.setViewedComponent (&channels, false);
        viewport.setScrollBarsShown (true, false);

        import.onClick = [this]
        {
            chooser = std::make_unique<juce::FileChooser> (T8 ("Lampen wählen: GDTF oder grandMA2"), juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads"), "*.gdtf;*.xml;*.xmlp");
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems, [this] (const juce::FileChooser& c) { load (c.getResults()); });
        };
        browse.setTooltip (T8 ("Durchsucht die Lampen der auf diesem PC installierten grandMA2 onPC"));
        browse.setEnabled (maLibrary != juce::File());
        browse.onClick = [this]
        {
            browser.setVisible (true);
            browser.toFront (false);
            browser.open (maLibrary);
            browser.search.grabKeyboardFocus();
        };
        browser.onClose = [this] { browser.setVisible (false); };
        browser.onImport = [this] (juce::Array<juce::File> files)
        {
            if (files.isEmpty()) return;
            browser.setVisible (false);
            load (files);
        };
        create.onClick = [this] { edit ({}, {}, {}, { Slot { "Dimmer" }, Slot { "ColorAdd_R" }, Slot { "ColorAdd_G" }, Slot { "ColorAdd_B" } }); };
        copy.onClick = [this]
        {
            if (const auto t = light.findType (key)) edit (t->manufacturer, t->name + " Kopie", {}, t->slots);
        };
        store.onClick = [this]
        {
            auto k = key;
            const auto r = light.saveCustom (k, manufacturer.getText(), name.getText(), mode.getText(), channels.slots);
            if (r.wasOk()) show (k);
            message.setText (r.getErrorMessage(), juce::dontSendNotification);
        };
        erase.onClick = [this]
        {
            question = ask (*this, T8 ("Lampe löschen"), T8 ("Diesen Lampentyp aus der Bibliothek löschen? Die Datei landet im Papierkorb."), T8 ("Löschen"), [this]
            {
                const auto r = light.removeType (key);
                if (r.wasOk()) show (light.getTypes().front()->key);
                message.setText (r.getErrorMessage(), juce::dontSendNotification);
            });
        };
        for (auto* c : std::initializer_list<juce::Component*> { &list, &import, &browse, &create, &copy, &store, &erase, &manufacturer, &name, &mode, &viewport, &message }) addAndMakeVisible (c);
        addChildComponent (info);
        addChildComponent (browser);
        light.addChangeListener (this);
        show (light.getTypes().front()->key);
    }
    ~TypesPage() override { light.removeChangeListener (this); }

    void changeListenerCallback (juce::ChangeBroadcaster*) override
    {
        list.updateContent();
        list.repaint();
    }

    void load (const juce::Array<juce::File>& files)
    {
        juce::StringArray errors;
        juce::String last;
        for (auto& f : files)
            if (const auto r = light.importFixture (f, last); r.failed()) errors.add (f.getFileName() + ": " + r.getErrorMessage());
        if (last.isNotEmpty()) show (last);
        message.setText (errors.joinIntoString (" "), juce::dontSendNotification);
    }
    void edit (const juce::String& m, const juce::String& n, const juce::String& mo, std::vector<Slot> slots)
    {
        key.clear();
        list.deselectAllRows();
        fill (m, n, mo, std::move (slots), true);
        name.grabKeyboardFocus();
    }
    void fill (const juce::String& m, const juce::String& n, const juce::String& mo, std::vector<Slot> slots, bool editable)
    {
        manufacturer.setText (m, false);
        name.setText (n, false);
        mode.setText (mo, false);
        for (auto* e : { &manufacturer, &name, &mode }) e->setEnabled (editable);
        store.setEnabled (editable);
        copy.setEnabled (! editable && ! slots.empty());
        info.setVisible (slots.empty());
        viewport.setVisible (! slots.empty());
        channels.setSlots (std::move (slots), editable);
        const auto t = light.findType (key);
        erase.setEnabled (t != nullptr && t->file != juce::File());
        message.setText ({}, juce::dontSendNotification);
        repaint();
    }
    void show (const juce::String& k)
    {
        const auto t = light.findType (k);
        if (t == nullptr) return;
        key = k;
        list.updateContent();
        for (int i = 0; i < getNumRows(); ++i)
            if (light.getTypes()[(size_t) i]->key == k) list.selectRow (i);
        juce::String text;
        for (auto& m : t->modes)
        {
            text << "Modus \"" << m->name << "\": " << m->footprint << T8 (" DMX-Kanäle\n");
            for (auto& c : m->channels)
            {
                text << "   " << c.offsets[0] << (c.offsets.size() > 1 ? " (" + juce::String (8 * (int) c.offsets.size()) + " Bit)" : juce::String()) << "  " << c.name << "\n";
            }
        }
        info.setText (t->notes.joinIntoString ("\n") + (t->notes.isEmpty() ? "" : "\n\n") + text, false);
        fill (t->manufacturer, t->name, t->modes.size() == 1 ? t->modes[0]->name : juce::String ((int) t->modes.size()) + " Modi", t->slots, t->isCustom());
    }

    int getNumRows() override { return (int) light.getTypes().size(); }
    void selectedRowsChanged (int row) override
    {
        if (juce::isPositiveAndBelow (row, getNumRows()) && light.getTypes()[(size_t) row]->key != key) show (light.getTypes()[(size_t) row]->key);
    }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (! juce::isPositiveAndBelow (row, getNumRows())) return;
        const auto& t = *light.getTypes()[(size_t) row];
        if (selected) g.fillAll (colours::accent.withAlpha (0.3f));
        g.setFont (uiFont (13.0f));
        g.setColour (colours::text);
        g.drawText (t.title(), 8, 0, w - 90, h, juce::Justification::centredLeft, true);
        g.setColour (colours::dimText);
        g.drawText (t.isCustom() ? "eigene" : t.key.startsWith ("gdtf:") ? "GDTF" : t.key.startsWith ("ma2:") ? "grandMA2" : "mitgeliefert", w - 88, 0, 80, h, juce::Justification::centredRight);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (10);
        auto left = area.removeFromLeft (area.getWidth() * 2 / 5);
        area.removeFromLeft (14);
        browser.setBounds (area);
        auto r = left.removeFromBottom (rowHeight);
        left.removeFromBottom (gap);
        const int third = (r.getWidth() - 2 * gap) / 3;
        import.setBounds (r.removeFromLeft (third)); r.removeFromLeft (gap);
        browse.setBounds (r.removeFromLeft (third)); r.removeFromLeft (gap);
        create.setBounds (r);
        list.setBounds (left);
        message.setBounds (area.removeFromBottom (22));
        r = area.removeFromBottom (rowHeight);
        area.removeFromBottom (gap);
        store.setBounds (r.removeFromLeft (110)); r.removeFromLeft (gap);
        copy.setBounds (r.removeFromLeft (190)); r.removeFromLeft (gap);
        erase.setBounds (r.removeFromLeft (100));
        r = area.removeFromTop (rowHeight);
        manufacturer.setBounds (r.removeFromLeft (r.getWidth() / 3 - gap)); r.removeFromLeft (gap);
        mode.setBounds (r.removeFromRight (r.getWidth() / 2 - gap)); r.removeFromRight (gap);
        name.setBounds (r);
        header = area.removeFromTop (28);
        viewport.setBounds (area);
        info.setBounds (area);
        channels.setSize (area.getWidth() - viewport.getScrollBarThickness() - 4, channels.getHeight());
    }
    void paint (juce::Graphics& g) override
    {
        g.setColour (colours::dimText);
        g.setFont (uiFont (13.0f));
        g.drawText (info.isVisible() ? T8 ("Aus der importierten Datei gelesen, nicht bearbeitbar") : T8 ("Ein Eintrag je DMX-Kanal, in der Reihenfolge der Anleitung deiner Lampe: Funktion und Ruhewert (0–255)"), header, juce::Justification::centredLeft, true);
    }

    LightManager& light;
    juce::ListBox list;
    juce::TextButton import { "Datei importieren ..." }, browse { "MA2-Bibliothek ..." }, create { "Neue Lampe" }, copy { "Als eigene Lampe kopieren" }, store { "Speichern" }, erase { T8 ("Löschen") };
    juce::TextEditor manufacturer, name, mode, info;
    SlotList channels;
    juce::Viewport viewport;
    juce::Label message;
    juce::Rectangle<int> header;
    juce::String key;
    MaBrowser browser;
    const juce::File maLibrary { findMaLibrary() };
    juce::ScopedMessageBox question;
    std::unique_ptr<juce::FileChooser> chooser;
};

//==============================================================================
struct ConnectionPage : juce::Component, juce::ListBoxModel, juce::ChangeListener
{
    explicit ConnectionPage (LightManager& m) : light (m)
    {
        protocol.addItem ("Art-Net", 1);
        protocol.addItem ("sACN (E1.31)", 2);
        prepare (target, "automatisch an alle", 15, "0123456789.");
        prepare (first, "0", 5, "0123456789");
        prepareHint (message);
        const auto changed = [this] { store(); };
        protocol.onChange = changed;
        adapter.onChange = changed;
        for (auto* e : { &target, &first }) { e->onReturnKey = changed; e->onFocusLost = changed; }
        refreshAdapters.onClick = [this] { fill(); };
        find.onClick = [this] { light.searchNodes(); update(); };
        find.setTooltip (T8 ("Fragt das Netzwerk nach Art-Net-Geräten. Windows fragt beim ersten Mal eventuell nach der Firewall."));
        nodes.setModel (this);
        nodes.setRowHeight (24);
        for (auto* c : std::initializer_list<juce::Component*> { &protocol, &adapter, &target, &first, &refreshAdapters, &find, &nodes, &message }) addAndMakeVisible (c);
        light.addChangeListener (this);
        fill();
    }
    ~ConnectionPage() override
    {
        for (auto* e : { &target, &first }) e->onFocusLost = nullptr;
        light.removeChangeListener (this);
    }
    void changeListenerCallback (juce::ChangeBroadcaster*) override { update(); }

    void fill()
    {
        const auto& c = light.getConfig();
        protocol.setSelectedId (c.sacn ? 2 : 1, juce::dontSendNotification);
        adapters = NetAdapter::all();
        adapter.clear (juce::dontSendNotification);
        adapter.addItem ("Windows entscheidet", 1);
        adapter.setSelectedId (c.adapter.isEmpty() ? 1 : 0, juce::dontSendNotification);
        adapter.setTextWhenNothingSelected (c.adapter + " (nicht verbunden)");
        for (int i = 0; i < (int) adapters.size(); ++i)
        {
            adapter.addItem (adapters[(size_t) i].name + "  " + adapters[(size_t) i].address, i + 2);
            if (adapters[(size_t) i].name == c.adapter) adapter.setSelectedId (i + 2, juce::dontSendNotification);
        }
        target.setText (c.target, false);
        first.setText (juce::String (c.sacn ? c.firstSacn : c.firstArtnet), false);
        update();
    }
    void store()
    {
        auto c = light.getConfig();
        const bool switched = c.sacn != (protocol.getSelectedId() == 2);
        c.sacn = protocol.getSelectedId() == 2;
        if (const int i = adapter.getSelectedId(); i == 1) c.adapter.clear();
        else if (i > 1) c.adapter = adapters[(size_t) i - 2].name;
        if (switched) target.setText ({}, false);          // eine Art-Net-Adresse stünde dem Multicast von sACN im Weg
        c.target = target.getText();
        if (! switched) (c.sacn ? c.firstSacn : c.firstArtnet) = first.getText().getIntValue();
        const auto r = light.setConfig (c);
        message.setText (r.getErrorMessage(), juce::dontSendNotification);
        if (r.wasOk()) first.setText (juce::String (c.sacn ? light.getConfig().firstSacn : light.getConfig().firstArtnet), false);
        update();
        resized();
        repaint();
    }
    void update()
    {
        juce::String error;
        const bool sacn = light.getConfig().sacn;           // hat keine Suche, der Node holt sich sein Universum selbst
        find.setVisible (! sacn);
        nodes.setVisible (! sacn);
        target.setTextToShowWhenEmpty (sacn ? T8 ("leer lassen (Multicast)") : juce::String ("automatisch an alle"), colours::dimText);
        found = light.getNodes (error);
        find.setEnabled (! light.isSearching());
        find.setButtonText (light.isSearching() ? "Suche ..." : "Node suchen");
        if (error.isNotEmpty()) message.setText (error, juce::dontSendNotification);
        nodes.updateContent();
        nodes.repaint();
        // Die Suche meldet sich kurz bevor ihr Thread endet; dann noch einmal nachsehen.
        if (light.isSearching()) juce::Timer::callAfterDelay (300, [safe = juce::Component::SafePointer<ConnectionPage> (this)] { if (safe != nullptr) safe->update(); });
    }

    int getNumRows() override { return juce::jmax (1, (int) found.size()); }
    void listBoxItemDoubleClicked (int row, const juce::MouseEvent&) override
    {
        if (! juce::isPositiveAndBelow (row, (int) found.size())) return;
        target.setText (found[(size_t) row].address, false);
        store();
    }
    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected) override
    {
        if (selected) g.fillAll (colours::accent.withAlpha (0.3f));
        g.setFont (uiFont (13.0f));
        g.setColour (found.empty() ? colours::dimText : colours::text);
        juce::String line = light.isSearching() ? T8 ("Suche läuft ...") : T8 ("Noch kein Node gefunden");
        if (juce::isPositiveAndBelow (row, (int) found.size()))
        {
            const auto& n = found[(size_t) row];
            juce::StringArray outs;
            for (const int o : n.outputs) outs.add (juce::String (o));
            line = n.address + "   " + (n.longName.isNotEmpty() ? n.longName : n.shortName) + (outs.isEmpty() ? juce::String() : "   Universen " + outs.joinIntoString (", "));
        }
        g.drawText (line, 8, 0, w - 16, h, juce::Justification::centredLeft, true);
    }

    void resized() override
    {
        auto area = getLocalBounds().reduced (16, 14);
        const auto row = [&area] { auto r = area.removeFromTop (rowHeight); area.removeFromTop (9); return r.withTrimmedLeft (190); };
        protocol.setBounds (row().withWidth (200));
        auto r = row();
        adapter.setBounds (r.removeFromLeft (360)); r.removeFromLeft (gap);
        refreshAdapters.setBounds (r.removeFromLeft (110));
        target.setBounds (row().withWidth (200));
        first.setBounds (row().withWidth (80));
        if (! light.getConfig().sacn)
        {
            find.setBounds (row().withWidth (140));
            nodes.setBounds (area.removeFromTop (110).withTrimmedLeft (190));
        }
        area.removeFromTop (gap);
        message.setBounds (area.removeFromTop (24));
        text = area;
    }
    void paint (juce::Graphics& g) override
    {
        auto area = getLocalBounds().reduced (16, 14);
        g.setColour (colours::text);
        g.setFont (uiFont (14.0f));
        const bool sacn = light.getConfig().sacn;
        for (auto* t : { "Protokoll", "Netzwerkanschluss", "IP-Adresse des Nodes", "Erstes Universum im Netz", "Art-Net-Geräte" })
        {
            if (sacn && juce::String (t).startsWith ("Art-Net")) break;
            g.drawText (T8 (t), area.removeFromTop (rowHeight).removeFromLeft (186), juce::Justification::centredLeft);
            area.removeFromTop (9);
        }
        g.setColour (colours::dimText);
        g.setFont (uiFont (13.0f));
        const auto numbers = T8 ("Djing-Universum 1 wird als das hier angegebene Universum gesendet, Universum 2 als das nächste und so weiter. Am Node müssen dieselben Nummern eingestellt sein.\n");
        const auto how = sacn ? T8 ("sACN braucht keine Suche und keine IP-Adresse: Wähle den Anschluss, an dem der Node hängt, und stelle den Node auf sACN. Er nimmt sich sein Universum selbst aus dem Netz.\n")
                              : T8 ("Wähle den Anschluss, an dem der Node hängt, und trage möglichst seine IP-Adresse ein; ohne Adresse sendet Djing an alle Geräte im Netz. Doppelklick auf einen gefundenen Node übernimmt sie.\n");
        g.drawFittedText (numbers + how + T8 ("grandMA3 onPC 4Port Node: auf Mode 2 (grandMA2) und sACN stellen, so ist er mit Djing geprüft. Über Art-Net ging die Lampe an diesem Node alle paar Sekunden kurz aus."), text, juce::Justification::topLeft, 8);
    }

    LightManager& light;
    juce::ComboBox protocol, adapter;
    juce::TextEditor target, first;
    juce::TextButton refreshAdapters { "Aktualisieren" }, find { "Node suchen" };
    juce::ListBox nodes;
    juce::Label message;
    juce::Rectangle<int> text;
    std::vector<NetAdapter> adapters;
    std::vector<ArtNode> found;
};
}

//==============================================================================
LightView::LightView (ControlRegistry& r, LightManager& m)
    : registry (r), light (m), output (r, "light.output", "AUSGABE", colours::accent), blackout (r, "light.blackout", "BLACKOUT", colours::warning),
      strobe (r, "light.strobe", "STROBE FREI", colours::warning), master (r, "light.master", {}, colours::accent, BoundSlider::Style::horizontal),
      store (r, "light.store", "SPEICHERN", colours::warning), clear (r, "light.clear", "HANDWERTE LEEREN", colours::warning),
      kind (r, "light.store.kind", { "Preset: alles", "Preset: Dimmer", "Preset: Farbe", "Preset: Position", "Preset: Strahl" })
{
    status.setFont (uiFont (13.0f));
    status.setMinimumHorizontalScale (0.8f);
    strobe.setTooltip (T8 ("Erst eingeschaltet dürfen Lampen blitzen. Vorsicht, schnelle Blitze können epileptische Anfälle auslösen."));
    for (auto* c : std::initializer_list<juce::Component*> { &output, &blackout, &strobe, &master, &status, &store, &kind, &clear, &hint, &tabs }) addAndMakeVisible (c);
    prepareHint (hint);
    light.confirm = [this] (const juce::String& what, std::function<void()> action)
    {
        question = ask (*this, T8 ("Überschreiben"), what + T8 (" ist belegt. Mit den aktuellen Werten überschreiben?"), T8 ("Überschreiben"), std::move (action));
    };
    light.onHint = [this] (const juce::String& text)
    {
        message = text;
        messageUntil = juce::Time::getMillisecondCounter() + 8000;
        timerCallback();
    };
    const auto bg = colours::panel;
    tabs.addTab ("Steuern & Patch", bg, new ControlPage (r, m), true);
    auto* show = new LightShowPage (r, m);
    auto* phasers = new PhaserPage (r, m);
    show->onEditPhaser = [this, phasers] (int i) { showTab (2); phasers->show (i); };
    tabs.addTab ("Show", bg, show, true);
    tabs.addTab ("Effekte", bg, phasers, true);
    tabs.addTab ("Layout", bg, new LayoutPage (r, m), true);
    tabs.addTab ("Macros", bg, new MacroPage (r, m), true);
    tabs.addTab ("Lampenbibliothek", bg, new TypesPage (m), true);
    tabs.addTab ("Verbindung", bg, new ConnectionPage (m), true);
    tabs.setColour (juce::TabbedComponent::backgroundColourId, bg);
    tabs.setColour (juce::TabbedComponent::outlineColourId, colours::outline);
    setWantsKeyboardFocus (true);
    setSize (1240, 816);
    timerCallback();
    startTimer (250);
}

LightView::~LightView()
{
    light.confirm = nullptr;
    light.onHint = nullptr;
}

void LightView::timerCallback()
{
    if (juce::Time::getMillisecondCounter() > messageUntil) message.clear();
    const int hands = light.countTouched();
    hint.setColour (juce::Label::textColourId, message.isNotEmpty() || hands > 0 ? colours::warning : colours::dimText);
    hint.setText (message.isNotEmpty() ? message : registry.get ("light.store").isOn() ? T8 ("Jetzt eine Gruppe, ein Preset, einen Effekt (hängt einen Schritt an), das GO eines Abspielers oder ein Layout (nimmt die Lampen auf) drücken")
                  : hands == 0 ? T8 ("Keine Handwerte, die Cues haben freie Bahn")
                               : juce::String (hands) + (hands == 1 ? T8 (" Lampe") : T8 (" Lampen")) + T8 (" von Hand gesetzt, das geht vor alle Cues"), juce::dontSendNotification);
    const auto s = light.getStatus();
    const auto& c = light.getConfig();
    const auto name = juce::String (c.sacn ? "sACN" : "Art-Net") + T8 (" → ") + (c.target.isNotEmpty() ? c.target : c.sacn ? "Multicast" : "Broadcast");
    status.setColour (juce::Label::textColourId, s.error.isNotEmpty() ? colours::warning : colours::dimText);
    status.setText (s.error.isNotEmpty() ? s.error : ! registry.get ("light.output").isOn() ? "Ausgabe aus" : s.universes == 0 ? name + ", noch keine Lampen"
                    : name + ", " + juce::String (s.universes) + (s.universes == 1 ? " Universum, " : " Universen, ") + juce::String (s.packetsPerSecond) + " Pakete/s", juce::dontSendNotification);
}

bool LightView::keyPressed (const juce::KeyPress& key)
{
    if (key == juce::KeyPress ('9', juce::ModifierKeys::ctrlModifier, 0)) registry.get ("light.blackout").toggle();
    else if (key == juce::KeyPress ('8', juce::ModifierKeys::ctrlModifier, 0)) registry.get ("ui.show.light").set (0.0);
    else return false;
    return true;
}

void LightView::paint (juce::Graphics& g)
{
    g.fillAll (colours::background);
    g.setColour (colours::text);
    g.setFont (uiFont (13.0f, true));
    g.drawText ("MASTER", master.getX() - 64, master.getY(), 60, master.getHeight(), juce::Justification::centredLeft);
}

void LightView::resized()
{
    auto area = getLocalBounds();
    auto bar = area.removeFromTop (46).reduced (10, 9);
    output.setBounds (bar.removeFromLeft (100)); bar.removeFromLeft (gap);
    blackout.setBounds (bar.removeFromLeft (100)); bar.removeFromLeft (gap);
    strobe.setBounds (bar.removeFromLeft (110)); bar.removeFromLeft (80);
    master.setBounds (bar.removeFromLeft (220)); bar.removeFromLeft (16);
    status.setBounds (bar);
    bar = area.removeFromTop (36).reduced (10, 0).withTrimmedBottom (8);
    store.setBounds (bar.removeFromLeft (100)); bar.removeFromLeft (gap);
    kind.setBounds (bar.removeFromLeft (150)); bar.removeFromLeft (gap);
    clear.setBounds (bar.removeFromLeft (150)); bar.removeFromLeft (gap);
    hint.setBounds (bar);
    tabs.setBounds (area);
}

//==============================================================================
namespace
{
struct LightWindow : juce::DocumentWindow
{
    LightWindow (ControlRegistry& r, LightManager& m, juce::Component* parent) : DocumentWindow ("Djing - Licht", colours::background, allButtons), registry (r)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new LightView (r, m), true);
        setResizable (true, false);
        setResizeLimits (1060, 736, 8000, 8000);
        centreAroundComponent (parent, getWidth(), getHeight());
        setVisible (true);
    }
    void closeButtonPressed() override { registry.get ("ui.show.light").set (0.0); }
    ControlRegistry& registry;
};
std::unique_ptr<LightWindow> lightWindow;
}

void showLightWindow (ControlRegistry& r, LightManager& m, juce::Component* parent)
{
    if (lightWindow != nullptr) return lightWindow->toFront (true);
    lightWindow = std::make_unique<LightWindow> (r, m, parent != nullptr ? parent->getTopLevelComponent() : nullptr);
}

void closeLightWindow() { lightWindow.reset(); }
}
