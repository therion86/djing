#include "Playback.h"
#include "core/Text.h"
#include <cmath>

namespace dj::light
{
namespace
{
constexpr const char* softDimmerKey = "*Dimmer";

double blend (const Channel& c, double from, double to, double p)
{
    const auto* a = c.functionAt ((juce::uint32) from);
    return a != nullptr && a == c.functionAt ((juce::uint32) to) && fades (a->attribute) ? std::round (from + (to - from) * p) : to;
}

/** Kanal zu einem Schlüssel; -1 = gerechneter Dimmer, -2 = hat diese Lampe nicht. */
int findChannel (const Mode& m, const juce::String& key)
{
    const bool soft = key == softDimmerKey;
    if (soft && m.hasSoftDimmer) return -1;
    const auto wanted = soft ? juce::String ("Dimmer") : key;
    for (size_t i = 0; i < m.channels.size(); ++i)
        if (m.channels[i].key == wanted) return (int) i;
    return key == "Dimmer" && m.hasSoftDimmer ? -1 : -2;
}

juce::uint32 toRaw (const Channel& c, double v) { return (juce::uint32) std::llround (juce::jlimit (0.0, 1.0, v) * (double) c.maximum()); }
bool usable (const Fixture& f) { return f.mode != nullptr && f.values.size() == f.mode->channels.size() && f.touched.size() == f.values.size(); }
double running (double base, const Wave* w, const BeatNow& beat) { return w == nullptr ? base : w->relative ? base + w->at (beat) : w->at (beat); }
double current (const Layer::Move& m, const Layer& l, const Moment& t)
{
    const auto from = running (m.from, m.fromWave.get(), t.beat), to = running (m.to, m.toWave.get(), t.beat);
    return juce::jlimit (0.0, 1.0, from + (to - from) * l.progress (t.now));
}
double rawOf (const Channel& c, double base, const Wave* w, const BeatNow& beat)
{
    if (w == nullptr) return base;
    if (isDimmerValue (c, (juce::uint32) base)) return (double) dimmerRaw (c, w->at (beat));
    return std::round (juce::jlimit (0.0, (double) c.maximum(), running (base, w, beat)));
}

std::vector<Fixture> withoutHand (const std::vector<Fixture>& fixtures, const Layers& layers, const Moment& now)
{
    auto result = fixtures;
    for (auto& f : result) f.release();
    compose (result, layers, now);
    return result;
}
}

juce::String categoryName (Category c)
{
    switch (c)
    {
        case Category::dimmer:   return "Dimmer";
        case Category::colour:   return "Farbe";
        case Category::position: return "Position";
        case Category::beam:     return "Strahl";
        default:                 return "Alles";
    }
}

Category categoryOf (const juce::String& key)
{
    const auto a = key.trimCharactersAtStart ("*");
    if (a.startsWith ("Dimmer")) return Category::dimmer;
    if (a.startsWith ("Color") || a.startsWith ("CT")) return Category::colour;
    if (a.startsWith ("Pan") || a.startsWith ("Tilt") || a.startsWith ("Position")) return Category::position;
    return Category::beam;
}

Category categoryOf (const Look& look)
{
    std::optional<Category> found;
    for (auto& [id, values] : look)
        for (auto& [key, v] : values)
        {
            const auto c = categoryOf (key);
            if (found && *found != c) return Category::all;
            found = c;
        }
    return found.value_or (Category::all);
}

Values takeHand (const Fixture& f, Category category)
{
    Values result;
    if (! usable (f)) return result;
    const auto wanted = [category] (const juce::String& key) { return category == Category::all || categoryOf (key) == category; };
    if (f.dimmerTouched.state == Touch::hand && wanted (softDimmerKey))
        result[softDimmerKey] = { f.dimmerTouched.wave != nullptr ? f.dimmerTouched.base : f.virtualDimmer, f.dimmerTouched.preset, f.dimmerTouched.fx };
    for (size_t i = 0; i < f.values.size(); ++i)
        if (const auto& c = f.mode->channels[i]; f.touched[i].state == Touch::hand && wanted (c.key))
            result[c.key] = { (f.touched[i].wave != nullptr ? f.touched[i].base : (double) f.values[i]) / (double) c.maximum(), f.touched[i].preset, f.touched[i].fx };
    return result;
}

void applyByHand (Fixture& f, const Values& values, int preset)
{
    if (! usable (f)) return;
    for (auto& [key, v] : values)
    {
        const int i = findChannel (*f.mode, key);
        const Touch t { Touch::hand, preset > 0 ? preset : v.preset, v.fx, nullptr, 0.0 };
        if (i == -1)     { f.virtualDimmer = juce::jlimit (0.0, 1.0, v.value); f.dimmerTouched = t; }
        else if (i >= 0) { f.values[(size_t) i] = toRaw (f.mode->channels[(size_t) i], v.value); f.touched[(size_t) i] = t; }
    }
}

bool applyConverted (Fixture& f, const Fixture& source, const Values& values)
{
    if (! usable (f) || ! usable (source)) return false;
    auto reference = source;
    reference.reset();
    applyByHand (reference, values);
    bool any = false;
    for (const int p : { 0, 2, 3, 4, 5, 6, 7 })                 // Dimmer und Farben; Position und Gobo sind je Bauart anders
    {
        const auto channels = channelsFor (reference, p);
        const bool stored = std::any_of (channels.begin(), channels.end(), [&] (int i) { return (i < 0 ? reference.dimmerTouched : reference.touched[(size_t) i]).state == Touch::hand; });
        if (! stored) continue;
        if (const auto v = getParameter (reference, p); v && setParameter (f, p, *v))
        {
            f.touch (channelsFor (f, p));
            for (const int from : channels)
                if (const auto& fx = (from < 0 ? reference.dimmerTouched : reference.touched[(size_t) from]).fx; fx.phaser > 0)
                    for (const int i : channelsFor (f, p)) (i < 0 ? f.dimmerTouched : f.touched[(size_t) i]).fx = fx;
            any = true;
        }
    }
    return any;
}

//==============================================================================
void bindWaves (Fixture& f, const PhaserPool& pool)
{
    if (! usable (f)) return;
    const auto bind = [&] (Touch& t, int channel)
    {
        if (t.state != Touch::hand || t.fx.phaser <= 0 || t.wave != nullptr) return;
        t.base = channel < 0 ? f.virtualDimmer : (double) f.values[(size_t) channel];
        if (t.fx.phaser <= (int) pool.size()) t.wave = makeWave (f, channel, pool[(size_t) t.fx.phaser - 1], t.fx);
        if (t.wave == nullptr) t.fx = {};
    };
    bind (f.dimmerTouched, -1);
    for (size_t i = 0; i < f.touched.size(); ++i) bind (f.touched[i], (int) i);
}

Fixture withBases (const Fixture& f)
{
    auto result = f;
    if (f.dimmerTouched.wave != nullptr) result.virtualDimmer = f.dimmerTouched.base;
    for (size_t i = 0; i < f.touched.size() && i < f.values.size(); ++i)
        if (f.touched[i].wave != nullptr) result.values[i] = (juce::uint32) f.touched[i].base;
    return result;
}

void compose (std::vector<Fixture>& fixtures, const Layers& layers, const Moment& t)
{
    for (auto& f : fixtures)
    {
        if (! usable (f)) continue;
        for (size_t i = 0; i < f.values.size(); ++i)
        {
            const auto& c = f.mode->channels[i];
            if (f.touched[i].state != Touch::hand) { f.touched[i] = {}; f.values[i] = c.open; }
            else if (const auto* w = f.touched[i].wave.get()) f.values[i] = (juce::uint32) rawOf (c, f.touched[i].base, w, t.beat);
        }
        if (f.dimmerTouched.state != Touch::hand) { f.dimmerTouched = {}; f.virtualDimmer = 0.0; }
        else if (const auto* w = f.dimmerTouched.wave.get()) f.virtualDimmer = juce::jlimit (0.0, 1.0, w->at (t.beat));
    }
    for (auto& layer : layers)
    {
        const double p = layer->progress (t.now), level = layer->level();
        for (auto& m : layer->moves)
        {
            if (m.fixture >= fixtures.size() || (! m.hasTarget && ! layer->releasing && p >= 1.0)) continue;
            auto& f = fixtures[m.fixture];
            if (! usable (f) || m.channel >= (int) f.values.size()) continue;
            auto& touch = m.channel < 0 ? f.dimmerTouched : f.touched[(size_t) m.channel];
            if (touch.state == Touch::hand) continue;
            if (m.level)
            {
                auto v = current (m, *layer, t) * level;
                if (m.channel < 0) f.virtualDimmer = touch.state == Touch::cue ? juce::jmax (f.virtualDimmer, v) : v;
                else
                {
                    const auto& c = f.mode->channels[(size_t) m.channel];
                    if (touch.state == Touch::cue) v = juce::jmax (v, dimmerLevel (c, f.values[(size_t) m.channel]));
                    f.values[(size_t) m.channel] = dimmerRaw (c, v);
                }
            }
            else
            {
                const auto& c = f.mode->channels[(size_t) m.channel];
                auto& raw = f.values[(size_t) m.channel];
                const double from = rawOf (c, m.from, m.fromWave.get(), t.beat);
                raw = (juce::uint32) (layer->releasing ? from : blend (c, from, m.hasTarget ? rawOf (c, m.to, m.toWave.get(), t.beat) : (double) raw, p));
            }
            touch.state = Touch::cue;
        }
    }
}

std::shared_ptr<Layer> makeLayer (const std::vector<Fixture>& fixtures, const Layers& layers, const Layer* previous, const Look& target, const PhaserPool& pool, const Moment& t)
{
    const auto visible = withoutHand (fixtures, layers, t);
    auto result = std::make_shared<Layer>();
    result->startMs = t.now;
    std::map<std::pair<size_t, int>, const Layer::Move*> old;
    if (previous != nullptr)
        for (auto& m : previous->moves) old[{ m.fixture, m.channel }] = &m;
    // Ein laufender Phaser läuft während der Überblendung weiter, statt einzufrieren.
    const auto leave = [&] (Layer::Move& m, const Layer::Move* before)
    {
        if (before != nullptr && before->toWave != nullptr && before->level == m.level)
        {
            m.from = before->to;
            m.fromWave = before->toWave;
        }
        else if (m.level) m.from = before != nullptr && before->level ? current (*before, *previous, t) : 0.0;
        else              m.from = (double) visible[m.fixture].values[(size_t) m.channel];
    };

    for (size_t n = 0; n < fixtures.size(); ++n)
    {
        const auto& f = visible[n];
        const auto found = target.find (f.id);
        if (found == target.end() || ! usable (f)) continue;
        for (auto& [key, v] : found->second)
        {
            Layer::Move m;
            m.fixture = n;
            m.channel = findChannel (*f.mode, key);
            if (m.channel == -2) continue;
            if (m.channel < 0) { m.level = true; m.to = juce::jlimit (0.0, 1.0, v.value); }
            else
            {
                const auto& c = f.mode->channels[(size_t) m.channel];
                const auto raw = toRaw (c, v.value);
                m.level = isDimmerValue (c, raw);
                m.to = m.level ? dimmerLevel (c, raw) : (double) raw;
            }
            if (v.fx.phaser > 0 && v.fx.phaser <= (int) pool.size()) m.toWave = makeWave (f, m.channel, pool[(size_t) v.fx.phaser - 1], v.fx);
            const auto before = old.find ({ n, m.channel });
            leave (m, before != old.end() ? before->second : nullptr);
            if (before != old.end()) old.erase (before);
            result->moves.push_back (std::move (m));
        }
    }
    // Was der Executor bisher hielt und jetzt nicht mehr: Helligkeit nach null, der Rest zu dem, was darunter liegt.
    if (previous != nullptr)
        for (auto& [where, m] : old)
        {
            if (where.first >= visible.size() || (! m->hasTarget && previous->progress (t.now) >= 1.0)) continue;
            const auto& f = visible[where.first];
            if (! usable (f) || where.second >= (int) f.values.size()) continue;
            Layer::Move gone;
            gone.fixture = m->fixture;
            gone.channel = m->channel;
            gone.level = m->level;
            gone.hasTarget = false;
            leave (gone, m);
            result->moves.push_back (std::move (gone));
        }
    return result;
}

std::shared_ptr<Layer> makeRelease (const std::vector<Fixture>& fixtures, const Layers& layers, const Layer& previous, const Moment& t)
{
    static const PhaserPool none;
    auto result = makeLayer (fixtures, layers, &previous, {}, none, t);
    result->releasing = true;
    return result;
}

//==============================================================================
juce::var lookToVar (const Look& look)
{
    auto* o = new juce::DynamicObject();
    const juce::var result (o);
    for (auto& [id, values] : look)
    {
        auto* f = new juce::DynamicObject();
        o->setProperty (juce::String (id), juce::var (f));
        for (auto& [key, v] : values)
            f->setProperty (key, v.fx.phaser > 0 ? juce::var (juce::Array<juce::var> { v.value, v.preset, v.fx.phaser, v.fx.index, v.fx.count })
                                 : v.preset > 0 ? juce::var (juce::Array<juce::var> { v.value, v.preset }) : juce::var (v.value));
    }
    return result;
}

Look lookFromVar (const juce::var& v)
{
    Look result;
    if (const auto* o = v.getDynamicObject())
        for (auto& f : o->getProperties())
            if (const auto* values = f.value.getDynamicObject(); values != nullptr && f.name.toString().getIntValue() > 0)
                for (auto& e : values->getProperties())
                {
                    const double value = e.value.isArray() ? (double) e.value[0] : (double) e.value;
                    if (! std::isfinite (value)) continue;
                    auto& s = result[f.name.toString().getIntValue()][e.name.toString()];
                    s.value = juce::jlimit (0.0, 1.0, value);
                    if (! e.value.isArray()) continue;
                    s.preset = juce::jmax (0, (int) e.value[1]);
                    if (e.value.size() < 5) continue;
                    s.fx.phaser = juce::jlimit (0, numLightPhasers, (int) e.value[2]);
                    s.fx.count = juce::jlimit (1, 4096, (int) e.value[4]);
                    s.fx.index = juce::jlimit (0, s.fx.count - 1, (int) e.value[3]);
                }
    return result;
}
}
