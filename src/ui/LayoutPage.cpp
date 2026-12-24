#include "LayoutPage.h"
#include "ControlMenu.h"

namespace dj
{
using namespace lightui;
using namespace light;
namespace
{
constexpr std::pair<const char*, juce::uint32> palette[] { { "Standard", 0 }, { "Rot", 0xffc83a3a }, { "Orange", 0xffd97a26 }, { "Gelb", 0xffc9a821 }, { "Grün", 0xff3b9b4a }, { "Türkis", 0xff229c94 },
                                                           { "Blau", 0xff3468c9 }, { "Violett", 0xff7d4cc4 }, { "Magenta", 0xffc2418f }, { "Weiß", 0xffc9ced6 }, { "Grau", 0xff555d69 } };

/** Was gerade aus der Lampe kommt, einschließlich Master und Blackout. */
juce::Colour lampColour (const Fixture& f, double master, bool blackout, bool find)
{
    if (blackout || f.mode == nullptr) return juce::Colours::black;
    if (find) return juce::Colours::white.withMultipliedBrightness ((float) master);
    const auto level = getParameter (f, 0).value_or (0.0) * master;
    float rgb[] { 1.0f, 0.93f, 0.82f };
    if (const auto r = getParameter (f, 2), g = getParameter (f, 3), b = getParameter (f, 4); r && g && b)
    {
        const auto w = getParameter (f, 5).value_or (0.0);
        rgb[0] = (float) juce::jmin (1.0, *r + w); rgb[1] = (float) juce::jmin (1.0, *g + w); rgb[2] = (float) juce::jmin (1.0, *b + w);
    }
    return juce::Colour::fromFloatRGBA (rgb[0] * (float) level, rgb[1] * (float) level, rgb[2] * (float) level, 1.0f);
}

bool isFader (const ControlRegistry& r, const LayoutItem& i)
{
    const auto* c = i.kind == ItemKind::control ? r.find (i.control) : nullptr;
    return c != nullptr && c->spec.kind == ControlKind::continuous;
}
}

/** Taste mit eigener Farbe, eigenem Bild und dem Zustand dessen, was sie bedient. */
struct LayoutPage::Button : BoundButton
{
    Button (LayoutPage& p, const juce::String& controlId) : BoundButton (p.registry, controlId, {}, colours::accent), page (p), bound (p.registry.get (controlId)) {}
    ~Button() override
    {
        // Wechselt die Taste selbst das Layout, verschwindet sie noch gedrückt. Ohne das bliebe die Funktion hängen.
        if (bound.spec.kind == ControlKind::trigger && isDown()) bound.set (0.0);
    }
    void refresh (const LayoutItem& i)
    {
        const auto& id = bound.spec.id;
        const auto slot = [&id] (const char* prefix) { return id.startsWith (prefix) ? id.substring ((int) std::strlen (prefix)).getIntValue() - 1 : -1; };
        auto& m = page.light;
        bool lit = false, store = false;
        std::optional<juce::Colour> strip;
        juce::String below;
        const bool saving = page.registry.get ("light.store").isOn();
        if (const int g = slot ("light.group."); g >= 0)
        {
            const auto& ids = m.getGroup (g).ids;
            lit = ! ids.empty() && std::all_of (ids.begin(), ids.end(), [&m] (int f) { return m.isSelected (f); });
            store = saving;
        }
        else if (const int p = slot ("light.preset."); p >= 0) { strip = m.getColour (m.getPreset (p)); store = saving; }
        else if (const int f = slot ("light.phaser."); f >= 0) { lit = m.isPhaserOn (f); store = saving; }
        else if (const int a = slot ("light.macro."); a >= 0) lit = m.isMacroRunning (a);
        else if (const int l = slot ("light.layout."); l >= 0) { lit = m.getShownLayout() == l; store = saving; }
        else if (const int e = slot ("light.exec."); e >= 0 && id.endsWith (".go"))
        {
            const auto& x = m.getExecutor (e);
            lit = m.isRunning (e);
            store = saving;
            if (lit && x.current < (int) x.cues.size()) below = x.cues[(size_t) x.current].name;
        }
        const auto now = i.label.isNotEmpty() ? i.label : controlTitle (page.registry, m, id);
        const State next { now, below, i.image, i.colour, strip, lit, store };
        if (next == state) return;
        state = next;
        setName (now);
        repaint();
    }
    void paintButton (juce::Graphics& g, bool over, bool down) override
    {
        const auto area = getLocalBounds().toFloat().reduced (1.0f);
        const bool lit = bound.spec.kind == ControlKind::toggle ? bound.isOn() : state.lit;
        const auto base = state.colour != 0 ? juce::Colour (state.colour) : colours::raised;
        juce::Path shape;
        shape.addRoundedRectangle (area, 4.0f);
        g.setColour (down ? base.brighter (0.4f) : over ? base.brighter (0.12f) : base);
        g.fillPath (shape);
        const auto picture = page.imageOf (state.image);
        if (picture.isValid())
        {
            const juce::Graphics::ScopedSaveState keep (g);
            g.reduceClipRegion (shape);
            g.drawImage (picture, area, juce::RectanglePlacement::fillDestination);
            if (down) g.fillAll (juce::Colours::white.withAlpha (0.25f));
        }
        const float size = juce::jlimit (9.0f, 26.0f, area.getHeight() * 0.27f);
        auto space = area.reduced (4.0f, 2.0f);
        if (state.strip)
        {
            g.setColour (*state.strip);
            g.fillRoundedRectangle (space.removeFromBottom (juce::jmax (4.0f, area.getHeight() * 0.1f)), 2.0f);
        }
        if (picture.isValid())                      // Schrift auf dem Bild lesbar halten
        {
            space = space.removeFromBottom (size * 1.5f);
            g.setColour (juce::Colours::black.withAlpha (0.6f));
            g.fillRoundedRectangle (space, 2.0f);
        }
        const bool bright = ! picture.isValid() && base.getPerceivedBrightness() > 0.65f;
        g.setColour (bright ? juce::Colours::black : colours::text);
        g.setFont (uiFont (size, true));
        if (state.below.isNotEmpty() && ! picture.isValid() && space.getHeight() > size * 2.4f)
        {
            auto line = space.removeFromBottom (size * 1.2f);
            g.setFont (uiFont (size * 0.8f));
            g.drawFittedText (state.below, line.toNearestInt(), juce::Justification::centred, 1, 0.7f);
            g.setFont (uiFont (size, true));
        }
        g.drawFittedText (state.text, space.toNearestInt(), juce::Justification::centred, picture.isValid() ? 1 : juce::jmax (1, (int) (space.getHeight() / (size * 1.15f))), 0.7f);
        g.setColour (state.store ? colours::warning : lit ? (state.colour != 0 ? juce::Colours::white : colours::accent) : colours::outline);
        g.drawRoundedRectangle (area, 4.0f, state.store || lit ? 2.5f : 1.0f);
        if (const auto learn = page.registry.getLearnMode()) drawLearnFrame (g, getLocalBounds(), learn->state (bound));
    }
    struct State
    {
        juce::String text, below, image;
        juce::uint32 colour = 0;
        std::optional<juce::Colour> strip;
        bool lit = false, store = false;
        bool operator== (const State&) const = default;
    };
    LayoutPage& page;
    Control& bound;
    State state;
};

//==============================================================================
/** Zeichnet Bilder, Texte und Lampen selbst; nur Tasten und Fader sind eigene Komponenten. */
struct LayoutPage::Canvas : juce::Component
{
    explicit Canvas (LayoutPage& p) : page (p) { setName ("Layout"); setOpaque (true); }

    struct LampState
    {
        juce::Colour colour;
        juce::String text;
        bool selected = false, problem = false;
        bool operator== (const LampState&) const = default;
    };

    float scale() const { return juce::jmin ((float) getWidth() / layoutWidth, (float) getHeight() / layoutHeight); }
    juce::Point<float> origin() const { return { ((float) getWidth() - layoutWidth * scale()) * 0.5f, ((float) getHeight() - layoutHeight * scale()) * 0.5f }; }
    juce::Rectangle<float> toScreen (juce::Rectangle<float> r) const { return r * scale() + origin(); }
    juce::Point<float> toLayout (juce::Point<float> p) const { return (p - origin()) / juce::jmax (0.001f, scale()); }
    juce::Point<float> limited (juce::Point<float> p) const { return { juce::jlimit (0.0f, layoutWidth, p.x), juce::jlimit (0.0f, layoutHeight, p.y) }; }

    LampState stateOf (const LayoutItem& i) const
    {
        const auto* f = page.light.find (i.lamp);
        if (f == nullptr) return {};
        const bool on = page.light.isSelected (f->id);
        return { lampColour (*f, page.registry.get ("light.master").get(), page.registry.get ("light.blackout").isOn(), on && page.registry.get ("light.highlight").isOn()),
                 i.label.isNotEmpty() ? i.label : f->name, on, f->mode == nullptr };
    }

    /** Übernimmt das Layout; neu gezeichnet wird nur, was sich geändert hat. */
    void show (const Layout& next)
    {
        if (! (next == shown) || states.size() != next.items.size())
        {
            const auto structure = [] (const Layout& l) { juce::StringArray a; for (auto& i : l.items) a.add (i.kind == ItemKind::control ? i.control : juce::String()); return a; };
            const bool rebuild = children.size() != next.items.size() || structure (next) != structure (shown);
            shown = next;
            if (rebuild)
            {
                children.clear();
                for (auto& i : shown.items)
                {
                    std::unique_ptr<juce::Component> c;
                    if (isFader (page.registry, i)) c = std::make_unique<BoundSlider> (page.registry, i.control, " ", colours::accent, i.area.getHeight() > i.area.getWidth() ? BoundSlider::Style::vertical : BoundSlider::Style::horizontal);
                    else if (i.kind == ItemKind::control) c = std::make_unique<Button> (page, i.control);
                    if (c != nullptr) addAndMakeVisible (*c);
                    children.push_back (std::move (c));
                }
                allowClicks();
            }
            states.assign (shown.items.size(), {});
            for (size_t n = 0; n < states.size(); ++n) if (shown.items[n].kind == ItemKind::lamp) states[n] = stateOf (shown.items[n]);
            place();
            repaint();
        }
        for (size_t n = 0; n < shown.items.size(); ++n)
        {
            const auto& i = shown.items[n];
            if (auto* b = dynamic_cast<Button*> (children[n].get())) b->refresh (i);
            else if (auto* s = dynamic_cast<BoundSlider*> (children[n].get())) s->setLabel (i.label.isNotEmpty() ? i.label : controlTitle (page.registry, page.light, i.control));
            else if (i.kind == ItemKind::lamp)
                if (const auto now = stateOf (i); ! (now == states[n]))
                {
                    states[n] = now;
                    repaint (toScreen (i.area).getSmallestIntegerContainer().expanded (3));
                }
        }
    }
    void allowClicks()
    {
        for (auto& c : children) if (c != nullptr) c->setInterceptsMouseClicks (! page.editing, ! page.editing);
    }
    void place()
    {
        for (size_t n = 0; n < children.size(); ++n)
            if (children[n] != nullptr) children[n]->setBounds (toScreen (shown.items[n].area).toNearestInt().reduced (1));
    }
    void resized() override { place(); }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (colours::panel);
        const auto all = toScreen ({ 0.0f, 0.0f, layoutWidth, layoutHeight });
        g.setColour (colours::sunken);
        g.fillRect (all);
        const juce::Graphics::ScopedSaveState keep (g);
        g.reduceClipRegion (all.getSmallestIntegerContainer());
        for (auto& i : shown.items)
            if (i.kind == ItemKind::image)
            {
                if (const auto picture = page.imageOf (i.image); picture.isValid()) g.drawImage (picture, toScreen (i.area), juce::RectanglePlacement::centred);
                else
                {
                    g.setColour (colours::warning);
                    g.drawRect (toScreen (i.area), 1.0f);
                    g.setFont (uiFont (13.0f));
                    g.drawFittedText ("Bild fehlt: " + i.image, toScreen (i.area).toNearestInt(), juce::Justification::centred, 2);
                }
            }
        if (page.editing)
        {
            g.setColour (colours::outline.withAlpha (0.6f));
            for (float x = 100.0f; x < layoutWidth; x += 100.0f) g.fillRect (toScreen ({ x, 0.0f, 0.0f, layoutHeight }).withWidth (1.0f));
            for (float y = 100.0f; y < layoutHeight; y += 100.0f) g.fillRect (toScreen ({ 0.0f, y, layoutWidth, 0.0f }).withHeight (1.0f));
        }
        for (size_t n = 0; n < shown.items.size(); ++n)
        {
            const auto& i = shown.items[n];
            const auto area = toScreen (i.area);
            if (! g.clipRegionIntersects (area.getSmallestIntegerContainer())) continue;
            if (i.kind == ItemKind::text)
            {
                g.setColour (i.colour != 0 ? juce::Colour (i.colour) : colours::text);
                g.setFont (uiFont (juce::jmax (6.0f, area.getHeight() * 0.7f), true));
                g.drawText (i.label, area, juce::Justification::centredLeft, true);
            }
            else if (i.kind == ItemKind::lamp) paintLamp (g, area, states[n], i.colour);
            else if (isFader (page.registry, i))
            {
                g.setColour (i.colour != 0 ? juce::Colour (i.colour).withMultipliedBrightness (0.6f) : colours::raised);
                g.fillRoundedRectangle (area.reduced (1.0f), 4.0f);
            }
        }
        if (shown.items.empty())
            drawEmptyHint (g, all.toNearestInt(), page.editing ? T8 ("Mit \"+ Lampen\", \"+ Taste\" und \"+ Bild\" Elemente hinzufügen, dann mit der Maus anordnen") : T8 ("Dieses Layout ist leer. BEARBEITEN drücken oder Lampen wählen, SPEICHERN und dann das Layout drücken"));
    }
    static void paintLamp (juce::Graphics& g, juce::Rectangle<float> area, const LampState& s, juce::uint32 frame)
    {
        auto body = area.reduced (1.5f);
        const float textHeight = body.getHeight() > 30.0f ? juce::jlimit (9.0f, 18.0f, body.getHeight() * 0.22f) : 0.0f;
        const auto caption = body.removeFromBottom (textHeight);
        const float d = juce::jmax (4.0f, juce::jmin (body.getWidth(), body.getHeight()) - 3.0f);
        const auto dot = juce::Rectangle<float> (d, d).withCentre (body.getCentre());
        g.setColour (juce::Colours::black);
        g.fillEllipse (dot);
        g.setColour (s.colour);
        g.fillEllipse (dot);
        g.setColour (s.selected ? colours::accent : s.problem ? colours::warning : frame != 0 ? juce::Colour (frame) : colours::dimText.withAlpha (0.7f));
        g.drawEllipse (dot, s.selected ? 3.0f : 1.4f);
        if (textHeight <= 0.0f) return;
        g.setColour (s.selected ? colours::accent : colours::text);
        g.setFont (uiFont (textHeight * 0.85f));
        g.drawFittedText (s.text, caption.toNearestInt(), juce::Justification::centred, 1, 0.6f);
    }
    void paintOverChildren (juce::Graphics& g) override
    {
        if (page.editing)
            for (const int n : page.selection)
                if (juce::isPositiveAndBelow (n, (int) shown.items.size()))
                {
                    const auto r = toScreen (shown.items[(size_t) n].area);
                    g.setColour (colours::warning);
                    g.drawRect (r, 1.6f);
                    if (page.selection.size() == 1) g.fillRect (handle (r));
                }
        if (framing)
        {
            const auto r = toScreen (juce::Rectangle<float> (from, to));
            g.setColour (colours::accent.withAlpha (0.15f));
            g.fillRect (r);
            g.setColour (colours::accent);
            g.drawRect (r, 1.0f);
        }
    }
    static juce::Rectangle<float> handle (juce::Rectangle<float> r) { return juce::Rectangle<float> (12.0f, 12.0f).withCentre (r.getBottomRight()).translated (-5.0f, -5.0f); }

    int hit (juce::Point<float> p, bool lampsOnly) const
    {
        for (const bool pictures : { false, true })     // Bilder liegen immer hinten
            for (int n = (int) shown.items.size(); --n >= 0;)
                if (const auto& i = shown.items[(size_t) n]; i.area.contains (p) && (i.kind == ItemKind::image) == pictures && (! lampsOnly || i.kind == ItemKind::lamp)) return n;
        return -1;
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (page.registry.getLearnMode() != nullptr || e.mods.isPopupMenu()) return;
        from = to = limited (toLayout (e.position));
        if (page.editing) grabKeyboardFocus();                      // schließt eine angefangene Eingabe ab
        active = true;
        framing = moving = sizing = false;
        if (! page.editing) return;
        auto& picked = page.selection;
        start = shown;
        if (picked.size() == 1 && juce::isPositiveAndBelow (picked[0], (int) shown.items.size()) && handle (toScreen (shown.items[(size_t) picked[0]].area)).contains (e.position)) { sizing = true; return; }
        const int n = hit (from, false);
        const auto at = std::find (picked.begin(), picked.end(), n);
        if (n >= 0 && e.mods.isCtrlDown()) { if (at != picked.end()) picked.erase (at); else picked.push_back (n); }
        else if (n >= 0 && at == picked.end()) picked = { n };
        else if (n < 0 && ! e.mods.isCtrlDown()) picked.clear();
        // Ein großes Bild soll den Rahmen nicht verhindern: Es bewegt sich erst, wenn es schon gewählt war.
        moving = n >= 0 && ! e.mods.isCtrlDown() && (shown.items[(size_t) n].kind != ItemKind::image || at != picked.end());
        page.showItem();
        repaint();
    }
    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (! active || (! e.mouseWasDraggedSinceMouseDown() && ! framing)) return;
        to = limited (toLayout (e.position));
        const auto snap = [&e] (float v) { return e.mods.isAltDown() ? v : std::round (v / layoutGrid) * layoutGrid; };
        if (sizing)
        {
            auto& i = shown.items[(size_t) page.selection[0]];
            const auto old = start.items[(size_t) page.selection[0]].area;
            float w = snap (old.getWidth() + to.x - from.x), h = snap (old.getHeight() + to.y - from.y);
            if (i.kind == ItemKind::image && ! e.mods.isShiftDown()) h = w * old.getHeight() / old.getWidth();     // Seitenverhältnis halten
            i.area = keepInside (old.withSize (juce::jlimit (20.0f, layoutWidth - old.getX(), w), juce::jlimit (20.0f, layoutHeight - old.getY(), h)));
        }
        else if (moving) move (start, { snap (to.x - from.x), snap (to.y - from.y) });
        else framing = true;
        place();
        repaint();
    }
    void move (const Layout& origin, juce::Point<float> by)
    {
        // Die Gruppe stößt gemeinsam an den Rand, ihre Anordnung bleibt.
        for (const int n : page.selection)
        {
            const auto& a = origin.items[(size_t) n].area;
            by.x = juce::jlimit (-a.getX(), layoutWidth - a.getRight(), by.x);
            by.y = juce::jlimit (-a.getY(), layoutHeight - a.getBottom(), by.y);
        }
        for (const int n : page.selection) shown.items[(size_t) n].area = origin.items[(size_t) n].area + by;
    }
    void mouseUp (const juce::MouseEvent& e) override
    {
        if (! std::exchange (active, false)) return;
        const bool framed = std::exchange (framing, false);
        repaint();
        if (page.editing)
        {
            if (framed)
            {
                const juce::Rectangle<float> r (from, to);
                if (! e.mods.isCtrlDown()) page.selection.clear();
                for (int n = 0; n < (int) shown.items.size(); ++n)
                    if (r.contains (shown.items[(size_t) n].area) && std::find (page.selection.begin(), page.selection.end(), n) == page.selection.end()) page.selection.push_back (n);
                page.showItem();
            }
            else if (! (shown == start)) page.change ([now = shown] (Layout& l) { l = now; });
            return;
        }
        auto ids = e.mods.isCtrlDown() ? page.light.getSelection() : std::vector<int>();
        if (framed)
        {
            for (const int id : lampsInside (shown, from, to))
                if (std::find (ids.begin(), ids.end(), id) == ids.end()) ids.push_back (id);
        }
        else if (const int n = hit (from, true); n >= 0)
        {
            const int id = shown.items[(size_t) n].lamp;
            if (const auto at = std::find (ids.begin(), ids.end(), id); at != ids.end()) ids.erase (at);
            else ids.push_back (id);
        }
        page.light.select (ids);
    }
    bool keyPressed (const juce::KeyPress& k) override
    {
        if (! page.editing) return false;
        const float by = k.getModifiers().isShiftDown() ? 1.0f : layoutGrid;
        const auto nudge = [this] (float x, float y)
        {
            if (page.selection.empty()) return;
            move (Layout (shown), { x, y });
            page.change ([now = shown] (Layout& l) { l = now; });
        };
        if (k.isKeyCode (juce::KeyPress::leftKey)) nudge (-by, 0.0f);
        else if (k.isKeyCode (juce::KeyPress::rightKey)) nudge (by, 0.0f);
        else if (k.isKeyCode (juce::KeyPress::upKey)) nudge (0.0f, -by);
        else if (k.isKeyCode (juce::KeyPress::downKey)) nudge (0.0f, by);
        else if (k.isKeyCode (juce::KeyPress::deleteKey) || k.isKeyCode (juce::KeyPress::backspaceKey)) page.removeItems();
        else if (k == juce::KeyPress ('z', juce::ModifierKeys::ctrlModifier, 0)) page.undo();
        else if (k == juce::KeyPress ('a', juce::ModifierKeys::ctrlModifier, 0))
        {
            page.selection.clear();
            for (int n = 0; n < (int) shown.items.size(); ++n) page.selection.push_back (n);
            page.showItem();
            repaint();
        }
        else return false;
        return true;
    }

    LayoutPage& page;
    Layout shown, start;
    std::vector<std::unique_ptr<juce::Component>> children;
    std::vector<LampState> states;
    juce::Point<float> from, to;
    bool active = false, framing = false, moving = false, sizing = false;
};

//==============================================================================
LayoutPage::LayoutPage (ControlRegistry& r, LightManager& m) : registry (r), light (m), canvas (std::make_unique<Canvas> (*this))
{
    setName ("Layouts");
    for (int i = 0; i < numLightLayouts; ++i)
        addAndMakeVisible (*slots.emplace_back (std::make_unique<BoundButton> (r, lightSlotId ("layout", i), juce::String (i + 1), colours::accent)));
    edit.setColour (juce::TextButton::buttonOnColourId, colours::warning);
    edit.setTooltip (T8 ("Aus = bedienen, nichts lässt sich verschieben"));
    edit.onClick = [this] { setEditing (! editing); };
    lamps.setTooltip (T8 ("Legt die gewählten Lampen auf die Fläche, ohne Auswahl alle"));
    lamps.onClick = [this]
    {
        auto ids = light.getSelection();
        if (ids.empty()) for (auto& f : light.getFixtures()) ids.push_back (f.id);
        const auto before = light.getLayout (layout);
        const auto result = light.addLamps (layout, ids);
        message.setText (result.getErrorMessage(), juce::dontSendNotification);
        if (light.getLayout (layout) == before) return;
        history.push_back (before);
        selection.clear();
        for (int n = (int) before.items.size(); n < (int) light.getLayout (layout).items.size(); ++n) selection.push_back (n);
        refresh();
        showItem();
    };
    control.onClick = [this] { controlMenu (registry, light, false, [safe = SafePointer<LayoutPage> (this)] (const juce::String& id) { if (safe != nullptr) safe->addControl (id); }).showMenuAsync (juce::PopupMenu::Options().withTargetComponent (control)); };
    addPicture.onClick = [this] { selection.clear(); openImage(); };
    addText.onClick = [this]
    {
        change ([] (Layout& l)
        {
            LayoutItem i;
            i.kind = ItemKind::text;
            i.label = "Text";
            i.area = freePlace (l, 300.0f, 40.0f);
            l.items.push_back (i);
        });
        selection = { (int) light.getLayout (layout).items.size() - 1 };
        showItem();
        if (isShowing()) label.grabKeyboardFocus();
    };
    arrangement.onClick = [this] { openArrange(); };
    undoButton.setTooltip ("Strg+Z");
    undoButton.onClick = [this] { undo(); };
    remove.onClick = [this] { removeItems(); };
    colour.onClick = [this] { openColours(); };
    image.setTooltip ("Bild auf der Taste");
    image.onClick = [this]
    {
        juce::PopupMenu menu;
        menu.addItem (T8 ("Bild wählen ..."), [safe = SafePointer<LayoutPage> (this)] { if (safe != nullptr) safe->openImage(); });
        menu.addItem ("Bild entfernen", [safe = SafePointer<LayoutPage> (this)] { if (safe != nullptr) safe->changeItems ([] (LayoutItem& i) { if (i.kind == ItemKind::control) i.image.clear(); }); });
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (image));
    };
    front.onClick = [this] { order (true); };
    back.onClick = [this] { order (false); };

    prepare (name, "Name des Layouts", 30);
    name.onReturnKey = [this] { if (name.getText().trim() != light.getLayout (layout).name) change ([this] (Layout& l) { l.name = name.getText().trim(); }); };
    name.onFocusLost = name.onReturnKey;
    prepare (label, {}, 60);
    label.onReturnKey = [this]
    {
        if (selection.size() != 1 || ! juce::isPositiveAndBelow (selection[0], (int) light.getLayout (layout).items.size())) return;
        changeItems ([this] (LayoutItem& i) { i.label = label.getText().trim(); });
    };
    label.onFocusLost = label.onReturnKey;
    for (auto* e : { &width, &height })
    {
        prepare (*e, {}, 4, "0123456789");
        e->onReturnKey = [this, e]
        {
            const float v = (float) e->getText().getIntValue();
            const auto& items = light.getLayout (layout).items;
            if (selection.empty() || ! juce::isPositiveAndBelow (selection[0], (int) items.size())) return;
            const auto& first = items[(size_t) selection[0]].area;
            if (juce::roundToInt (e == &width ? first.getWidth() : first.getHeight()) == (int) v) return;       // nur durchgeklickt
            if (v >= 20.0f) changeItems ([this, e, v] (LayoutItem& i) { i.area = keepInside (e == &width ? i.area.withWidth (v) : i.area.withHeight (v)); });
            else showItem();
        };
        e->onFocusLost = e->onReturnKey;
    }
    prepareHint (message);
    captions = { { &name, "Layout" }, { &label, "Text" }, { &width, "Breite" }, { &height, "Höhe" } };
    for (auto* c : std::initializer_list<juce::Component*> { &edit, canvas.get() }) addAndMakeVisible (c);
    for (auto* c : std::initializer_list<juce::Component*> { &lamps, &control, &addPicture, &addText, &arrangement, &undoButton, &remove, &name, &label, &width, &height, &colour, &image, &front, &back, &message }) addChildComponent (c);
    canvas->setWantsKeyboardFocus (true);
    storing = r.subscribe ("light.store", [this] (double) { refresh(); });
    master = r.subscribe ("light.master", [this] (double) { refresh(); });
    blackout = r.subscribe ("light.blackout", [this] (double) { refresh(); });
    light.addChangeListener (this);
    layout = light.getShownLayout();
    canvas->show (light.getLayout (layout));
    refresh();
}

LayoutPage::~LayoutPage()
{
    for (auto* e : { &name, &label, &width, &height }) e->onFocusLost = nullptr;
    light.removeChangeListener (this);
}

void LayoutPage::refresh()
{
    if (canvas == nullptr) return;
    if (layout != light.getShownLayout())
    {
        if (name.hasKeyboardFocus (true)) name.onReturnKey();       // angefangener Name gehört noch zum bisherigen
        layout = light.getShownLayout();
        selection.clear();
        history.clear();
        message.setText ({}, juce::dontSendNotification);
        canvas->active = canvas->framing = false;
        showItem();
    }
    if (! isShowing() && getParentComponent() != nullptr && getPeer() != nullptr) return;       // verdeckte Seiten kosten nichts
    if (getParentComponent() == nullptr) return;
    const auto& l = light.getLayout (layout);
    // Lampen können aus dem Patch verschwinden; dann stimmen die Nummern der gewählten Elemente nicht mehr.
    if (l.items.size() != canvas->shown.items.size() && std::any_of (selection.begin(), selection.end(), [&l] (int n) { return n >= (int) l.items.size(); })) { selection.clear(); showItem(); }
    const bool saving = registry.get ("light.store").isOn();
    for (int i = 0; i < numLightLayouts; ++i)
    {
        auto& b = *slots[(size_t) i];
        const auto& n = light.getLayout (i).name;
        b.setButtonText (saving ? "+ " + juce::String (i + 1) : n.isNotEmpty() ? n : juce::String (i + 1));
        b.setLit (i == layout);
    }
    if (! (canvas->active && editing)) canvas->show (l);
    undoButton.setEnabled (! history.empty());
}

void LayoutPage::setEditing (bool on)
{
    editing = on;
    edit.setToggleState (on, juce::dontSendNotification);
    selection.clear();
    history.clear();
    message.setText ({}, juce::dontSendNotification);
    for (auto* c : std::initializer_list<juce::Component*> { &lamps, &control, &addPicture, &addText, &arrangement, &undoButton, &remove, &name, &label, &width, &height, &colour, &image, &front, &back, &message }) c->setVisible (on);
    canvas->allowClicks();
    showItem();
    resized();
    refresh();
    repaint();
}

void LayoutPage::change (const std::function<void (Layout&)>& action)
{
    auto l = light.getLayout (layout);
    action (l);
    if (l == light.getLayout (layout)) return;
    history.push_back (light.getLayout (layout));
    if (history.size() > 50) history.erase (history.begin());
    light.setLayout (layout, std::move (l));
    canvas->active = false;
    refresh();
    showItem();
}

void LayoutPage::changeItems (const std::function<void (LayoutItem&)>& action)
{
    change ([&] (Layout& l) { for (const int n : selection) if (juce::isPositiveAndBelow (n, (int) l.items.size())) action (l.items[(size_t) n]); });
}

void LayoutPage::undo()
{
    if (history.empty()) return;
    const auto l = history.back();
    history.pop_back();
    selection.clear();
    light.setLayout (layout, l);
    refresh();
    showItem();
    canvas->repaint();
}

void LayoutPage::removeItems()
{
    auto gone = selection;
    if (gone.empty()) return;
    selection.clear();
    std::sort (gone.rbegin(), gone.rend());
    change ([&gone] (Layout& l) { for (const int n : gone) if (n < (int) l.items.size()) l.items.erase (l.items.begin() + n); });
}

void LayoutPage::order (bool toFront)
{
    auto picked = selection;
    std::sort (picked.begin(), picked.end());
    if (picked.empty()) return;
    change ([&] (Layout& l)
    {
        std::vector<LayoutItem> chosen, rest;
        for (int n = 0; n < (int) l.items.size(); ++n) (std::binary_search (picked.begin(), picked.end(), n) ? chosen : rest).push_back (l.items[(size_t) n]);
        l.items = toFront ? rest : chosen;
        const auto& second = toFront ? chosen : rest;
        l.items.insert (l.items.end(), second.begin(), second.end());
    });
    const int first = toFront ? (int) (light.getLayout (layout).items.size() - picked.size()) : 0;
    for (size_t i = 0; i < picked.size(); ++i) picked[i] = first + (int) i;
    selection = picked;
    canvas->repaint();
}

void LayoutPage::addControl (const juce::String& id)
{
    if (! isLayoutControl (id) || registry.find (id) == nullptr) return;
    const bool fader = registry.get (id).spec.kind == ControlKind::continuous;
    change ([&] (Layout& l)
    {
        LayoutItem i;
        i.kind = ItemKind::control;
        i.control = id;
        i.area = fader ? freePlace (l, 70.0f, 200.0f) : freePlace (l, 130.0f, 70.0f);
        l.items.push_back (std::move (i));
    });
    selection = { (int) light.getLayout (layout).items.size() - 1 };
    showItem();
    canvas->repaint();
}

void LayoutPage::openImage()
{
    chooser = std::make_unique<juce::FileChooser> (T8 ("Bild wählen"), juce::File::getSpecialLocation (juce::File::userPicturesDirectory), "*.png;*.jpg;*.jpeg;*.gif");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c) { if (c.getResult().existsAsFile()) addImage (c.getResult()); });
}

void LayoutPage::addImage (const juce::File& f)
{
    juce::String file;
    const auto r = light.importImage (f, file);
    message.setText (r.getErrorMessage(), juce::dontSendNotification);
    if (r.failed()) return;
    const auto& items = light.getLayout (layout).items;
    if (std::any_of (selection.begin(), selection.end(), [&items] (int n) { return n < (int) items.size() && items[(size_t) n].kind == ItemKind::control; }))
        return changeItems ([&file] (LayoutItem& i) { if (i.kind == ItemKind::control) i.image = file; });
    const auto picture = imageOf (file);
    change ([&] (Layout& l)
    {
        LayoutItem i;
        i.kind = ItemKind::image;
        i.image = file;
        const float ratio = (float) picture.getHeight() / (float) juce::jmax (1, picture.getWidth()), w = juce::jmin (800.0f, 700.0f / juce::jmax (0.01f, ratio));
        i.area = keepInside (juce::Rectangle<float> (w, w * ratio).withCentre ({ layoutWidth * 0.5f, layoutHeight * 0.5f }));
        l.items.push_back (std::move (i));
    });
    selection = { (int) light.getLayout (layout).items.size() - 1 };
    showItem();
    canvas->repaint();
}

juce::Image LayoutPage::imageOf (const juce::String& file)
{
    if (file.isEmpty()) return {};
    if (const auto it = images.find (file); it != images.end()) return it->second;
    return images[file] = juce::ImageFileFormat::loadFrom (light.getImageFile (file));      // auch ein Fehlschlag wird gemerkt
}

void LayoutPage::openArrange()
{
    juce::PopupMenu menu;
    const auto add = [&] (const juce::String& title, Arrangement how)
    {
        menu.addItem (title, selection.size() > 1, false, [safe = SafePointer<LayoutPage> (this), how]
        {
            if (safe == nullptr) return;
            const auto items = safe->selection;
            safe->change ([&] (Layout& l) { if (std::all_of (items.begin(), items.end(), [&l] (int n) { return n < (int) l.items.size(); })) arrange (l, items, how); });
        });
    };
    add ("Als Reihe", Arrangement::row);
    add ("Als Spalte", Arrangement::column);
    add ("Als Raster", Arrangement::grid);
    add ("Als Kreis", Arrangement::circle);
    if (selection.size() < 2) { menu.addSeparator(); menu.addItem (T8 ("Zuerst mehrere Elemente wählen (Rahmen ziehen)"), false, false, [] {}); }
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (arrangement));
}

void LayoutPage::openColours()
{
    juce::PopupMenu menu;
    int id = 1;
    for (auto& [title, argb] : palette) menu.addColouredItem (id++, T8 (title), argb != 0 ? juce::Colour (argb).brighter (0.3f) : colours::text);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (colour), [safe = SafePointer<LayoutPage> (this)] (int result)
    {
        if (safe != nullptr && result > 0) safe->changeItems ([argb = palette[(size_t) result - 1].second] (LayoutItem& i) { i.colour = argb; });
    });
}

void LayoutPage::showItem()
{
    const auto& l = light.getLayout (layout);
    const auto* i = selection.size() == 1 && juce::isPositiveAndBelow (selection[0], (int) l.items.size()) ? &l.items[(size_t) selection[0]] : nullptr;
    const bool any = ! selection.empty();
    if (! name.hasKeyboardFocus (true)) name.setText (l.name, false);
    label.setText (i != nullptr ? i->label : juce::String(), false);
    const auto* lamp = i != nullptr && i->kind == ItemKind::lamp ? light.find (i->lamp) : nullptr;
    label.setTextToShowWhenEmpty (lamp != nullptr ? lamp->name : i != nullptr && i->kind == ItemKind::control ? controlTitle (registry, light, i->control) : juce::String(), colours::dimText);
    const auto* first = any && juce::isPositiveAndBelow (selection[0], (int) l.items.size()) ? &l.items[(size_t) selection[0]] : nullptr;
    width.setText (first != nullptr ? juce::String (juce::roundToInt (first->area.getWidth())) : juce::String(), false);
    height.setText (first != nullptr ? juce::String (juce::roundToInt (first->area.getHeight())) : juce::String(), false);
    label.setEnabled (i != nullptr && i->kind != ItemKind::image);
    for (auto* c : std::initializer_list<juce::Component*> { &width, &height, &colour, &front, &back, &remove }) c->setEnabled (any);
    image.setEnabled (std::any_of (selection.begin(), selection.end(), [&] (int n) { return n < (int) l.items.size() && l.items[(size_t) n].kind == ItemKind::control && ! isFader (registry, l.items[(size_t) n]); }));
}

void LayoutPage::resized()
{
    auto area = getLocalBounds().reduced (10);
    auto r = area.removeFromTop (rowHeight);
    edit.setBounds (r.removeFromRight (120));
    r.removeFromRight (gap);
    const int w = juce::jmin (130, (r.getWidth() + 4) / numLightLayouts);
    for (auto& b : slots) b->setBounds (r.removeFromLeft (w).withTrimmedRight (4));
    area.removeFromTop (8);
    if (editing)
    {
        const auto put = [] (juce::Rectangle<int>& row, juce::Component& c, int width_, int before = 0) { row.removeFromLeft (before); c.setBounds (row.removeFromLeft (width_)); row.removeFromLeft (gap); };
        r = area.removeFromTop (rowHeight);
        put (r, lamps, 90); put (r, control, 90); put (r, addPicture, 80); put (r, addText, 70); put (r, arrangement, 110, 10); put (r, undoButton, 100); put (r, remove, 80);
        message.setBounds (r);
        area.removeFromTop (gap);
        r = area.removeFromTop (rowHeight);
        put (r, name, 170, 52); put (r, label, 180, 40); put (r, width, 48, 52); put (r, height, 48, 46);
        put (r, colour, 80, 8); put (r, image, 74); put (r, front, 84); put (r, back, 90);
        area.removeFromTop (8);
    }
    canvas->setBounds (area);
}

void LayoutPage::paint (juce::Graphics& g)
{
    if (! editing) return;
    g.setColour (colours::dimText);
    g.setFont (uiFont (13.0f));
    for (auto& [c, title] : captions) g.drawText (T8 (title), c->getX() - 50, c->getY(), 46, c->getHeight(), juce::Justification::centredRight, true);
}
}
