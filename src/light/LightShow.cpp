#include "LightManager.h"
#include "core/Text.h"

/** Der Teil des LightManagers für Gruppen, Presets, Cues und Executoren. */
namespace dj
{
using namespace light;
namespace
{
/** Kürzester Schritt einer automatischen Folge: Schnelleres Umschalten wäre ein Stroboskop an der Sperre vorbei. */
constexpr double shortestStep = 0.2;
double seconds (double v, double limit) { return std::isfinite (v) ? juce::jlimit (0.0, limit, v) : 0.0; }
}

void LightManager::connectShow()
{
    const auto trigger = [this] (const juce::String& id, std::function<void()> action)
    {
        auto& c = registry.get (id);
        subscriptions.push_back (registry.subscribe (id, [&c, action, last = c.pressCount()] (double) mutable
        {
            if (const auto n = c.pressCount(); n != last) { last = n; action(); }
        }));
    };
    trigger ("light.clear", [this]
    {
        for (auto& f : fixtures) f.release();
        publish (false);
        reflect();
    });
    for (int i = 0; i < numLightGroups; ++i)
        trigger (lightSlotId ("group", i), [this, i] { pressed ("Gruppe " + juce::String (i + 1), [this, i] (bool o) { return storeGroup (i, o); }, [this, i] { selectGroup (i, false); }, ! groups[(size_t) i].ids.empty()); });
    for (int i = 0; i < numLightPresets; ++i)
        trigger (lightSlotId ("preset", i), [this, i]
        {
            const auto kind = (Category) juce::roundToInt (registry.get ("light.store.kind").get());
            pressed ("Preset " + juce::String (i + 1), [this, i, kind] (bool o) { return storePreset (i, kind, o); }, [this, i] { applyPreset (i); }, ! presets[(size_t) i].isEmpty());
        });
    for (int i = 0; i < numLightPhasers; ++i)
        trigger (lightSlotId ("phaser", i), [this, i] { pressed ({}, [this, i] (bool) { return addPhaserStep (i); }, [this, i] { applyPhaser (i); }, false); });
    for (int i = 0; i < numLightExecutors; ++i)
    {
        trigger (executorId (i, "go"), [this, i] { pressed ({}, [this, i] (bool) { return addCue (i); }, [this, i] { go (i); }, false); });
        trigger (executorId (i, "back"), [this, i] { back (i); });
        trigger (executorId (i, "off"), [this, i] { off (i); });
        subscriptions.push_back (registry.subscribe (executorId (i, "flash"), [this, i] (double v)
        {
            auto& started = flashStarted[(size_t) i];
            if (v >= 0.5 && ! isRunning (i) && ! executors[(size_t) i].cues.empty())
            {
                start (i, 0, 0.0, clock());
                executors[(size_t) i].nextAt = 0.0;     // gehalten wird nur der erste Cue
                started = true;
            }
            else if (v < 0.5 && started) stop (i, 0.0);
            publish (false);
        }));
        subscriptions.push_back (registry.subscribe (executorId (i, "fader"), [this, i] (double) { if (! layers.empty()) { publish (false); reflect (false); } }));
    }
}

void LightManager::say (const juce::String& text)
{
    if (onHint) onHint (text);
    else if (onMessage) onMessage (text);
}

/** Eine Taste mit zwei Aufgaben: Ist "Speichern" aktiv, belegt sie ihren Platz, sonst ruft sie ihn ab. */
void LightManager::pressed (const juce::String& what, std::function<juce::Result (bool)> store, std::function<void()> recall, bool occupied)
{
    auto& storing = registry.get ("light.store");
    if (! storing.isOn() || recalling) return recall();
    storing.set (0.0);
    const auto finish = [this, store] (bool overwrite) { if (const auto r = store (overwrite); r.failed()) say (r.getErrorMessage()); };
    if (! occupied) finish (false);
    else if (confirm) confirm (what, [finish] { finish (true); });
    else say (what + T8 (" ist belegt. Überschreiben geht nur bei offenem Lichtfenster."));
}

//==============================================================================
int LightManager::countTouched() const
{
    return (int) std::count_if (fixtures.begin(), fixtures.end(), [] (auto& f) { return f.isTouched(); });
}

Look LightManager::touchedLook (Category category, bool selectedOnly) const
{
    Look look;
    for (auto& f : fixtures)
        if (! selectedOnly || isSelected (f.id))
            if (auto v = takeHand (f, category); ! v.empty()) look[f.id] = std::move (v);
    return look;
}

/** Speichern und laufende Executoren an die neuen Inhalte anpassen. */
void LightManager::showChanged (bool looks)
{
    if (! looks)
    {
        save();
        return sendChangeMessage();
    }
    publish (true);
    reflect (false);
}

juce::Result LightManager::storeGroup (int i, bool overwrite)
{
    auto& g = groups[(size_t) i];
    if (selection.empty()) return juce::Result::fail (T8 ("Bitte zuerst Lampen auswählen."));
    if (! g.ids.empty() && ! overwrite) return juce::Result::fail ("Dieser Platz ist belegt.");
    if (g.name.isEmpty()) g.name = "Gruppe " + juce::String (i + 1);
    g.ids = selection;
    showChanged (false);
    return juce::Result::ok();
}

juce::Result LightManager::storePreset (int i, Category category, bool overwrite)
{
    auto& p = presets[(size_t) i];
    if (! p.isEmpty() && ! overwrite) return juce::Result::fail ("Dieser Platz ist belegt.");
    // Mit Auswahl zählt nur sie, sonst gerieten Werte von früher bedienten Lampen hinein.
    auto look = touchedLook (category, ! selection.empty());
    if (look.empty()) return juce::Result::fail (T8 ("Nichts zu speichern: Stelle bei den gewählten Lampen zuerst etwas von Hand ein."));
    for (auto& [id, values] : look)
        for (auto& [key, v] : values) v.preset = 0;
    if (p.name.isEmpty()) p.name = (categoryOf (look) == Category::all ? "Preset" : categoryName (categoryOf (look))) + " " + juce::String (i + 1);
    p.look = std::move (look);

    // Alles, was aus diesem Preset stammt, folgt ihm.
    const int slot = i + 1;
    forEachLook ([&] (Look& l)
    {
        for (auto& [id, values] : l)
            for (auto& [key, v] : values)
                if (v.preset == slot)
                {
                    const auto f = p.look.find (id);
                    if (f != p.look.end() && f->second.contains (key)) { v.value = f->second.at (key).value; v.fx = f->second.at (key).fx; }
                    else v.preset = 0;
                }
    });
    for (auto& f : fixtures)
    {
        const auto own = p.look.find (f.id);
        Values linked;
        if (own != p.look.end())
            for (auto& [key, v] : takeHand (f, Category::all))
                if (const auto now = own->second.find (key); now != own->second.end() && (v.preset == slot || (juce::exactlyEqual (v.value, now->second.value) && v.fx == now->second.fx))) linked[key] = now->second;
        for (auto& t : f.touched) if (t.preset == slot) t.preset = 0;
        if (f.dimmerTouched.preset == slot) f.dimmerTouched.preset = 0;
        applyByHand (f, linked, slot);
    }
    showChanged();
    return juce::Result::ok();
}

void LightManager::forEachLook (const std::function<void (Look&)>& action)
{
    for (auto& e : executors)
        for (auto& c : e.cues) action (c.look);
}

void LightManager::renameGroup (int i, const juce::String& name)
{
    if (name.trim().isEmpty() || groups[(size_t) i].ids.empty()) return;
    groups[(size_t) i].name = name.trim();
    showChanged (false);
}

void LightManager::renamePreset (int i, const juce::String& name)
{
    if (name.trim().isEmpty() || presets[(size_t) i].isEmpty()) return;
    presets[(size_t) i].name = name.trim();
    showChanged (false);
}

void LightManager::clearGroup (int i)
{
    groups[(size_t) i] = {};
    showChanged (false);
}

void LightManager::clearPreset (int i)
{
    presets[(size_t) i] = {};
    const auto forget = [slot = i + 1] (int& preset) { if (preset == slot) preset = 0; };
    forEachLook ([&] (Look& l) { for (auto& [id, values] : l) for (auto& [key, v] : values) forget (v.preset); });
    for (auto& f : fixtures)
    {
        for (auto& t : f.touched) forget (t.preset);
        forget (f.dimmerTouched.preset);
    }
    showChanged();
}

void LightManager::selectGroup (int i, bool add)
{
    if (groups[(size_t) i].ids.empty()) return;
    auto ids = add ? selection : std::vector<int>();
    for (const int id : groups[(size_t) i].ids)
        if (std::find (ids.begin(), ids.end(), id) == ids.end()) ids.push_back (id);
    select (ids);
}

void LightManager::applyPreset (int i)
{
    const auto& p = presets[(size_t) i];
    if (p.isEmpty()) return;
    bool any = false;
    for (auto& f : fixtures)
    {
        const auto own = p.look.find (f.id);
        if (! selection.empty() && ! isSelected (f.id)) continue;
        if (own != p.look.end()) { applyByHand (f, own->second, i + 1); any = true; continue; }
        if (selection.empty() || f.mode == nullptr) continue;
        // Lampe fehlt im Preset: Werte einer gleichen Lampe übernehmen, sonst Helligkeit und Farbe sinngemäß.
        const Fixture* source = nullptr;
        for (auto& [id, values] : p.look)
            if (const auto* o = find (id); o != nullptr && o->mode != nullptr && (source == nullptr || (source->mode != f.mode && o->mode == f.mode))) source = o;
        if (source == nullptr) continue;
        const auto& values = p.look.at (source->id);
        if (source->mode == f.mode) { applyByHand (f, values); any = true; }
        else any = applyConverted (f, *source, values) || any;
    }
    if (! any) return say (p.name + T8 (" passt nicht zu den gewählten Lampen."));
    publish (false);
    reflect();
}

std::optional<juce::Colour> LightManager::getColour (const Preset& p) const
{
    for (auto& [id, values] : p.look)
        if (const auto* f = find (id); f != nullptr && f->mode != nullptr)
        {
            auto copy = *f;
            copy.reset();
            applyByHand (copy, values);
            std::array<float, 3> rgb {};
            bool known = true;
            for (int c = 0; c < 3 && known; ++c)
            {
                const auto channels = channelsFor (copy, 2 + c);
                known = ! channels.empty() && copy.touched[(size_t) channels[0]].state == Touch::hand;
                if (known) rgb[(size_t) c] = (float) *getParameter (copy, 2 + c);
            }
            if (! known) continue;
            const auto w = channelsFor (copy, 5).empty() ? 0.0f : (float) *getParameter (copy, 5);
            for (auto& v : rgb) v = juce::jmin (1.0f, v + w);
            return juce::Colour::fromFloatRGBA (rgb[0], rgb[1], rgb[2], 1.0f);
        }
    return {};
}

//==============================================================================
namespace
{
/** Weiß, Amber und UV: müssen aus sein, damit die Farben eines Phasers stimmen. */
std::vector<int> otherColours (const Phaser& p)
{
    const auto used = p.parameters();
    const auto has = [&used] (int i) { return std::find (used.begin(), used.end(), i) != used.end(); };
    std::vector<int> result;
    if (has (2) || has (3) || has (4))
        for (const int i : { 5, 6, 7 }) if (! has (i)) result.push_back (i);
    return result;
}
Touch& touchOf (Fixture& f, int channel) { return channel < 0 ? f.dimmerTouched : f.touched[(size_t) channel]; }
}

bool LightManager::isPhaserOn (int i) const
{
    bool any = false;
    for (auto& f : fixtures)
        if (isSelected (f.id))
            for (const int p : phasers[(size_t) i].parameters())
                for (const int c : channelsFor (f, p))
                {
                    const auto& t = c < 0 ? f.dimmerTouched : f.touched[(size_t) c];
                    if (t.state != Touch::hand || t.fx.phaser != i + 1) return false;
                    any = true;
                }
    return any;
}

void LightManager::applyPhaser (int slot)
{
    const auto& p = phasers[(size_t) slot];
    if (p.isEmpty()) return;
    if (selection.empty()) return say (T8 ("Bitte zuerst Lampen oder eine Gruppe wählen, dann den Effekt drücken."));
    const auto used = p.parameters();
    const auto others = otherColours (p);
    std::vector<Fixture*> lamps;                // in der Reihenfolge der Auswahl
    for (const int id : selection)
        for (auto& f : fixtures)
            if (f.id == id && std::any_of (used.begin(), used.end(), [&f] (int q) { return ! channelsFor (f, q).empty(); })) lamps.push_back (&f);
    if (lamps.empty()) return say (p.name + T8 (" passt nicht zu den gewählten Lampen."));

    const bool remove = isPhaserOn (slot);
    bool dark = true;
    for (size_t n = 0; n < lamps.size(); ++n)
    {
        auto& f = *lamps[n];
        for (const int q : others)
        {
            const auto channels = channelsFor (f, q);
            if (remove) for (const int c : channels) touchOf (f, c) = {};
            else if (! channels.empty() && setParameter (f, q, 0.0)) f.touch (channels);
        }
        for (const int q : used)
        {
            const auto channels = channelsFor (f, q);
            const bool relative = p.relative && (q == 8 || q == 9);
            if (! remove && ! relative && ! channels.empty()) setParameter (f, q, p.steps[0].values.at (q));
            for (const int c : channels)
            {
                auto& t = touchOf (f, c);
                if (remove) { t = {}; continue; }
                // Eine schon laufende Bewegung behält ihre Mitte.
                if (relative && t.wave != nullptr && t.wave->relative && c >= 0) f.values[(size_t) c] = (juce::uint32) t.base;
                t = Touch { Touch::hand, 0, { slot + 1, (int) n, (int) lamps.size() }, nullptr, 0.0 };
            }
        }
        const bool dims = std::find (used.begin(), used.end(), 0) != used.end();
        const auto level = getParameter (f, 0);
        dark = dark && ! dims && level && *level <= 0.0;
    }
    publish (false);
    reflect();
    if (dark && ! remove) say (p.name + T8 (" läuft, aber der Dimmer dieser Lampen steht auf 0."));
}

/** Fertig gerechnete Verläufe verwerfen; publish() rechnet sie neu. */
void LightManager::rebindPhasers()
{
    for (auto& f : fixtures)
    {
        f = withBases (f);
        f.dimmerTouched.wave = nullptr;
        for (auto& t : f.touched) t.wave = nullptr;
    }
    rebuildLayers();
    publish (false);
}

void LightManager::setPhaser (int i, Phaser p, bool final)
{
    p.tidy();
    if (p.name.trim().isEmpty()) p.name = "Effekt " + juce::String (i + 1);
    if (p.isEmpty()) return clearPhaser (i);
    const bool changed = ! (p == phasers[(size_t) i]);
    phasers[(size_t) i] = std::move (p);
    if (changed) rebindPhasers();
    if (final) save();
}

juce::Result LightManager::takeStep (PhaserStep& step, bool relative) const
{
    const auto* f = first();
    if (f == nullptr) return juce::Result::fail (T8 ("Bitte zuerst eine Lampe wählen."));
    const auto still = withBases (*f);
    std::map<int, double> values;
    for (int p = 0; p < (int) lightParameters.size(); ++p)
    {
        if (relative && (p == 8 || p == 9)) continue;
        const auto channels = channelsFor (still, p);
        const bool byHand = std::any_of (channels.begin(), channels.end(), [&] (int c) { return (c < 0 ? still.dimmerTouched : still.touched[(size_t) c]).state == Touch::hand; });
        if (const auto v = getParameter (still, p); byHand && v) values[p] = *v;
    }
    if (values.empty()) return juce::Result::fail (T8 ("Nichts zu übernehmen: Stelle bei der ersten gewählten Lampe zuerst etwas von Hand ein."));
    if (relative)
        for (const int p : { 8, 9 }) if (step.values.contains (p)) values[p] = step.values.at (p);
    step.values = std::move (values);
    return juce::Result::ok();
}

juce::Result LightManager::addPhaserStep (int i)
{
    auto p = phasers[(size_t) i];
    if (p.isEmpty()) { p = {}; p.relative = false; p.name = "Effekt " + juce::String (i + 1); }
    if (p.steps.size() >= 32) return juce::Result::fail (T8 ("Mehr als 32 Schritte sind nicht möglich."));
    PhaserStep step;
    if (! p.steps.empty()) step = p.steps.back();
    if (const auto r = takeStep (step, p.relative); r.failed()) return r;
    p.steps.push_back (std::move (step));
    setPhaser (i, std::move (p), true);
    say (phasers[(size_t) i].name + ": Schritt " + juce::String (phasers[(size_t) i].steps.size()) + " gespeichert");
    return juce::Result::ok();
}

void LightManager::forgetPhaser (int slot)
{
    const auto forget = [slot] (Look& l) { for (auto& [id, values] : l) for (auto& [key, v] : values) if (v.fx.phaser == slot) v.fx = {}; };
    forEachLook (forget);
    for (auto& p : presets) forget (p.look);
    for (auto& f : fixtures)
    {
        const auto still = withBases (f);
        if (f.dimmerTouched.fx.phaser == slot) { f.virtualDimmer = still.virtualDimmer; f.dimmerTouched = Touch { Touch::hand, 0, {}, nullptr, 0.0 }; }
        for (size_t c = 0; c < f.touched.size(); ++c)
            if (f.touched[c].fx.phaser == slot) { f.values[c] = still.values[c]; f.touched[c] = Touch { Touch::hand, 0, {}, nullptr, 0.0 }; }
    }
}

void LightManager::clearPhaser (int i)
{
    phasers[(size_t) i] = {};
    forgetPhaser (i + 1);
    showChanged();
}

int LightManager::freePhaser() const
{
    for (int i = 0; i < numLightPhasers; ++i)
        if (phasers[(size_t) i].isEmpty()) return i;
    return -1;
}

//==============================================================================
juce::Result LightManager::addCue (int executor)
{
    auto& e = executors[(size_t) executor];
    if (e.cues.size() >= 500) return juce::Result::fail (T8 ("Mehr als 500 Cues je Abspieler sind nicht möglich."));
    Cue c;
    c.look = touchedLook (Category::all, false);
    if (c.look.empty()) return juce::Result::fail (T8 ("Nichts zu speichern: Stelle zuerst Lampen von Hand ein oder rufe ein Preset ab."));
    c.name = "Cue " + juce::String (e.cues.size() + 1);
    c.id = e.nextId++;
    if (e.name.isEmpty()) e.name = "Abspieler " + juce::String (executor + 1);
    e.cues.push_back (std::move (c));
    showChanged (false);
    return juce::Result::ok();
}

juce::Result LightManager::updateCue (int executor, int cue, bool replace)
{
    auto& cues = executors[(size_t) executor].cues;
    if (! juce::isPositiveAndBelow (cue, (int) cues.size())) return juce::Result::fail (T8 ("Bitte zuerst einen Cue wählen."));
    auto look = touchedLook (Category::all, false);
    if (look.empty()) return juce::Result::fail (T8 ("Keine Handwerte vorhanden."));
    auto& target = cues[(size_t) cue].look;
    if (replace) target = std::move (look);
    else
        for (auto& [id, values] : look)
            for (auto& [key, v] : values) target[id][key] = v;
    showChanged();
    return juce::Result::ok();
}

juce::Result LightManager::editCue (int executor, int cue, const juce::String& name, double fade, double follow)
{
    auto& cues = executors[(size_t) executor].cues;
    if (! juce::isPositiveAndBelow (cue, (int) cues.size())) return juce::Result::fail (T8 ("Bitte zuerst einen Cue wählen."));
    auto& c = cues[(size_t) cue];
    if (name.trim().isNotEmpty()) c.name = name.trim();
    c.fade = seconds (fade, 600.0);
    c.follow = follow < 0.0 ? -1.0 : juce::jmax (shortestStep - c.fade, seconds (follow, 3600.0));
    showChanged (false);
    return juce::Result::ok();
}

void LightManager::moveCue (int executor, int cue, int by)
{
    auto& e = executors[(size_t) executor];
    const int to = cue + by;
    if (! juce::isPositiveAndBelow (cue, (int) e.cues.size()) || ! juce::isPositiveAndBelow (to, (int) e.cues.size())) return;
    std::swap (e.cues[(size_t) cue], e.cues[(size_t) to]);
    if (e.current == cue) e.current = to;
    else if (e.current == to) e.current = cue;
    showChanged();
}

void LightManager::removeCue (int executor, int cue)
{
    auto& e = executors[(size_t) executor];
    if (! juce::isPositiveAndBelow (cue, (int) e.cues.size())) return;
    if (e.cues.size() == 1) return clearExecutor (executor);
    if (e.current == cue) stop (executor, 0.0);
    else if (e.current > cue) --e.current;
    e.cues.erase (e.cues.begin() + cue);
    showChanged();
}

void LightManager::loadCue (int executor, int cue)
{
    const auto& e = executors[(size_t) executor];
    if (! juce::isPositiveAndBelow (cue, (int) e.cues.size())) return;
    const auto look = tracked (e, cue);
    std::vector<int> ids;
    for (auto& f : fixtures)
        if (const auto v = look.find (f.id); v != look.end())
        {
            applyByHand (f, v->second);
            ids.push_back (f.id);
        }
    selection = ids;
    publish (false);
    reflect();
}

void LightManager::editExecutor (int i, const juce::String& name, double offFade, bool loop)
{
    auto& e = executors[(size_t) i];
    if (name.trim().isNotEmpty()) e.name = name.trim();
    e.offFade = seconds (offFade, 600.0);
    e.loop = loop;
    showChanged (false);
}

void LightManager::clearExecutor (int i)
{
    stop (i, 0.0);
    executors[(size_t) i] = {};
    showChanged();
}

//==============================================================================
/** Cues bauen aufeinander auf: Ein Wert gilt, bis ein späterer Cue ihn ändert. */
Look LightManager::tracked (const Executor& e, int cue) const
{
    Look result;
    for (int i = 0; i <= cue && i < (int) e.cues.size(); ++i)
        for (auto& [id, values] : e.cues[(size_t) i].look)
            for (auto& [key, v] : values) result[id][key] = v;
    return result;
}

void LightManager::start (int executor, int cue, double fade, double at)
{
    auto& e = executors[(size_t) executor];
    if (! juce::isPositiveAndBelow (cue, (int) e.cues.size())) return;
    const auto own = std::find_if (layers.begin(), layers.end(), [&] (auto& l) { return l->executor == executor; });
    auto layer = makeLayer (fixtures, layers, own != layers.end() ? own->get() : nullptr, tracked (e, cue), phasers, { at, tempo.at (at) });
    layer->executor = executor;
    layer->durationMs = fade * 1000.0;
    layer->fader = &registry.get (executorId (executor, "fader"));
    layer->flash = &registry.get (executorId (executor, "flash"));
    if (own != layers.end()) layers.erase (own);
    layers.push_back (std::move (layer));
    e.current = cue;
    const auto follow = e.cues[(size_t) cue].follow;
    const bool more = cue + 1 < (int) e.cues.size() || (e.loop && e.cues.size() > 1);
    e.nextAt = follow >= 0.0 && more ? at + juce::jmax (shortestStep, fade + follow) * 1000.0 : 0.0;
    flashStarted[(size_t) executor] = false;
    startTimer (25);
}

void LightManager::stop (int executor, double fade)
{
    auto& e = executors[(size_t) executor];
    e.current = -1;
    e.nextAt = 0.0;
    flashStarted[(size_t) executor] = false;
    for (auto& l : layers)
        if (l->executor == executor)
        {
            auto next = makeRelease (fixtures, layers, *l, moment());
            next->executor = executor;
            next->durationMs = fade * 1000.0;
            next->fader = l->fader;
            next->flash = l->flash;
            l = std::move (next);
            break;
        }
    if (fade <= 0.0) std::erase_if (layers, [executor] (auto& l) { return l->executor == executor; });
    if (! layers.empty()) startTimer (25);
}

/** Stellt laufende Executoren ohne Überblendung auf den aktuellen Inhalt ihrer Cues. */
void LightManager::rebuildLayers()
{
    if (layers.empty()) return;
    const auto old = std::exchange (layers, {});
    const auto now = moment();
    for (auto& l : old)
    {
        const auto& e = executors[(size_t) l->executor];
        if (l->releasing || e.current < 0) continue;
        auto layer = makeLayer (fixtures, layers, nullptr, tracked (e, e.current), phasers, now);
        layer->executor = l->executor;
        layer->startMs = l->startMs;
        layer->fader = l->fader;
        layer->flash = l->flash;
        layers.push_back (std::move (layer));
    }
}

void LightManager::goTo (int executor, int cue)
{
    const auto& cues = executors[(size_t) executor].cues;
    if (! juce::isPositiveAndBelow (cue, (int) cues.size())) return;
    start (executor, cue, cues[(size_t) cue].fade, clock());
    publish (false);
}

void LightManager::go (int executor)
{
    const auto& e = executors[(size_t) executor];
    if (e.cues.empty()) return say (T8 ("Abspieler ") + juce::String (executor + 1) + T8 (" ist leer. Lampen einstellen, SPEICHERN und dann dessen GO drücken."));
    const int next = e.current + 1;
    if (next < (int) e.cues.size()) goTo (executor, next);
    else if (e.loop) goTo (executor, 0);
}

void LightManager::back (int executor)
{
    if (const int i = executors[(size_t) executor].current; i > 0) goTo (executor, i - 1);
}

void LightManager::off (int executor)
{
    if (! isRunning (executor)) return;
    stop (executor, executors[(size_t) executor].offFade);
    publish (false);
}

void LightManager::advance()
{
    advanceMacros();
    const double now = clock();
    bool changed = false, moving = false;
    for (int i = 0; i < numLightExecutors; ++i)
    {
        auto& e = executors[(size_t) i];
        if (e.nextAt <= 0.0 || now < e.nextAt) continue;
        const int next = e.current + 1 < (int) e.cues.size() ? e.current + 1 : 0;
        // Vom geplanten Zeitpunkt an, damit sich Verspätungen des Timers nicht aufsummieren.
        start (i, next, e.cues[(size_t) next].fade, juce::jmax (e.nextAt, now - 100.0));
        changed = true;
    }
    changed = std::erase_if (layers, [now] (auto& l) { return l->releasing && l->progress (now) >= 1.0; }) > 0 || changed;
    bool waiting = anyMacroRunning();
    for (auto& l : layers) moving = moving || l->progress (now) < 1.0;
    for (auto& e : executors) waiting = waiting || e.nextAt > 0.0;
    const bool animated = std::any_of (layers.begin(), layers.end(), [] (auto& l) { return l->isAnimated(); }) || std::any_of (fixtures.begin(), fixtures.end(), [] (auto& f) { return f.isAnimated(); });
    const bool finished = ! moving && ! waiting && ! animated;
    if (finished) stopTimer();
    if (changed || finished)
    {
        publish (false);
        reflect (false);
        nextRefresh = now + 100.0;
    }
    else if (moving || animated ? now >= nextRefresh : wasMoving)
    {
        // Nur die Anzeige; der Sende-Thread rechnet die Überblendung selbst.
        nextRefresh = now + 100.0;
        compose (fixtures, layers, moment());
        reflect (false);
        sendChangeMessage();
    }
    wasMoving = moving;
}

//==============================================================================
/** Nummern entfernter Lampen können neu vergeben werden, daher dürfen sie nirgends stehen bleiben. */
void LightManager::forgetRemovedFixtures()
{
    const auto gone = [this] (int id) { return find (id) == nullptr; };
    for (auto& g : groups)
    {
        std::erase_if (g.ids, gone);
        if (g.ids.empty()) g = {};
    }
    for (int i = 0; i < numLightPresets; ++i)
        if (auto& p = presets[(size_t) i]; ! p.isEmpty() && std::erase_if (p.look, [&] (auto& v) { return gone (v.first); }) > 0 && p.isEmpty()) p = {};
    forEachLook ([&] (Look& l) { std::erase_if (l, [&] (auto& v) { return gone (v.first); }); });
    for (auto& l : layouts) std::erase_if (l.items, [&] (auto& i) { return i.kind == ItemKind::lamp && gone (i.lamp); });
}

void LightManager::loadShow (const juce::var& root)
{
    const auto each = [&root] (const char* list, int limit, auto&& use)
    {
        if (const auto* a = root[list].getArray())
            for (auto& v : *a)
                if (const int slot = (int) v["platz"] - 1; juce::isPositiveAndBelow (slot, limit)) use ((size_t) slot, v);
    };
    each ("gruppen", numLightGroups, [this] (size_t i, const juce::var& v)
    {
        groups[i].name = v["name"].toString();
        if (const auto* ids = v["lampen"].getArray())
            for (auto& id : *ids) groups[i].ids.push_back ((int) id);
    });
    each ("presets", numLightPresets, [this] (size_t i, const juce::var& v) { presets[i] = { v["name"].toString(), lookFromVar (v["werte"]) }; });
    each ("executoren", numLightExecutors, [this] (size_t i, const juce::var& v)
    {
        auto& e = executors[i];
        e.name = v["name"].toString();
        e.offFade = seconds ((double) v["ausblenden"], 600.0);
        e.loop = v["wiederholen"];
        e.nextId = juce::jmax (1, (int) v["naechste"]);
        if (const auto* cues = v["cues"].getArray())
            for (auto& c : *cues)
            {
                if (e.cues.size() >= 500) break;
                const double follow = (double) c["weiter"];
                e.cues.push_back ({ c["name"].toString(), seconds ((double) c["fade"], 600.0), follow < 0.0 ? -1.0 : seconds (follow, 3600.0), lookFromVar (c["werte"]), (int) c["id"] });
                if (auto& cue = e.cues.back(); cue.id <= 0) cue.id = e.nextId;
                e.nextId = juce::jmax (e.nextId, e.cues.back().id + 1);
            }
    });
    if (root["phaser"].isArray())               // sonst bleiben die Vorgaben aus dem Konstruktor
    {
        phasers = {};
        each ("phaser", numLightPhasers, [this] (size_t i, const juce::var& v) { phasers[i] = phaserFromVar (v["phaser"]); });
        if ((int) root["phaserVorgaben"] < 2)   // Show aus der Zeit vor den Sound-Phasern: freie Plätze damit füllen
            for (size_t i = firstSoundPhaser; i < phaserTemplates().size(); ++i)
                if (phasers[i].isEmpty()) phasers[i] = phaserTemplates()[i];
    }
    shownLayout = juce::jlimit (0, numLightLayouts - 1, (int) root["layout"] - 1);
    each ("layouts", numLightLayouts, [this] (size_t i, const juce::var& v)
    {
        layouts[i] = layoutFromVar (v["elemente"]);
        layouts[i].name = v["name"].toString();
        std::erase_if (layouts[i].items, [this] (auto& item) { return item.kind == ItemKind::control && registry.find (item.control) == nullptr; });
    });
    each ("macros", numLightMacros, [this] (size_t i, const juce::var& v)
    {
        macros[i] = macroFromVar (v["schritte"]);
        macros[i].name = v["name"].toString();
        std::erase_if (macros[i].steps, [this] (auto& s) { return registry.find (s.control) == nullptr; });
    });
    forgetRemovedFixtures();
}

void LightManager::saveShow (juce::DynamicObject& root) const
{
    auto* show = new juce::DynamicObject();
    root.setProperty ("show", juce::var (show));
    const auto entry = [] (juce::Array<juce::var>& list, size_t slot, const juce::String& name)
    {
        auto* o = new juce::DynamicObject();
        list.add (juce::var (o));
        o->setProperty ("platz", (int) slot + 1);
        o->setProperty ("name", name);
        return o;
    };
    juce::Array<juce::var> list;
    for (size_t i = 0; i < groups.size(); ++i)
        if (! groups[i].ids.empty())
        {
            juce::Array<juce::var> ids;
            for (const int id : groups[i].ids) ids.add (id);
            entry (list, i, groups[i].name)->setProperty ("lampen", ids);
        }
    show->setProperty ("gruppen", list);
    list.clear();
    for (size_t i = 0; i < presets.size(); ++i)
        if (! presets[i].isEmpty()) entry (list, i, presets[i].name)->setProperty ("werte", lookToVar (presets[i].look));
    show->setProperty ("presets", list);
    list.clear();
    for (size_t i = 0; i < phasers.size(); ++i)
        if (! phasers[i].isEmpty()) entry (list, i, phasers[i].name)->setProperty ("phaser", phaserToVar (phasers[i]));
    show->setProperty ("phaser", list);
    show->setProperty ("phaserVorgaben", 2);
    list.clear();
    for (size_t i = 0; i < executors.size(); ++i)
        if (const auto& e = executors[i]; ! e.cues.empty())
        {
            auto* o = entry (list, i, e.name);
            o->setProperty ("ausblenden", e.offFade);
            o->setProperty ("wiederholen", e.loop);
            o->setProperty ("naechste", e.nextId);
            juce::Array<juce::var> cues;
            for (auto& c : e.cues)
            {
                auto* q = new juce::DynamicObject();
                cues.add (juce::var (q));
                q->setProperty ("name", c.name);
                q->setProperty ("id", c.id);
                q->setProperty ("fade", c.fade);
                q->setProperty ("weiter", c.follow);
                q->setProperty ("werte", lookToVar (c.look));
            }
            o->setProperty ("cues", cues);
        }
    show->setProperty ("executoren", list);
    list.clear();
    for (size_t i = 0; i < layouts.size(); ++i)
        if (! (layouts[i] == Layout {})) entry (list, i, layouts[i].name)->setProperty ("elemente", layoutToVar (layouts[i]));
    show->setProperty ("layouts", list);
    show->setProperty ("layout", shownLayout + 1);
    list.clear();
    for (size_t i = 0; i < macros.size(); ++i)
        if (! macros[i].isEmpty()) entry (list, i, macros[i].name)->setProperty ("schritte", macroToVar (macros[i]));
    show->setProperty ("macros", list);
}
}
