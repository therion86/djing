#include "Fixture.h"
#include "core/ControlCatalog.h"
#include "core/Text.h"
#include <algorithm>
#include <map>
#include <cmath>

namespace dj::light
{
namespace
{
/** Attribute zu lightParameters. inverse: subtraktive Farbe, die denselben Wunsch umgekehrt erfüllt. */
struct Attributes { juce::StringArray direct, inverse; };
const std::array<Attributes, lightParameters.size()>& parameterAttributes()
{
    static const std::array<Attributes, lightParameters.size()> a { {
        { { "Dimmer" }, {} },
        { {}, {} },                                                 // Strobe: eigener Weg
        { { "ColorAdd_R", "ColorRGB_Red" }, { "ColorSub_C", "ColorRGB_Cyan" } },
        { { "ColorAdd_G", "ColorRGB_Green" }, { "ColorSub_M", "ColorRGB_Magenta" } },
        { { "ColorAdd_B", "ColorRGB_Blue" }, { "ColorSub_Y", "ColorRGB_Yellow" } },
        { { "ColorAdd_W", "ColorAdd_WW", "ColorAdd_CW" }, {} },
        { { "ColorAdd_A", "ColorAdd_RY" }, {} },
        { { "ColorAdd_UV" }, {} },
        { { "Pan" }, {} }, { { "Tilt" }, {} },
        { { "Zoom" }, {} }, { { "Focus1" }, {} }, { { "Iris" }, {} },
        { { "Color1" }, {} }, { { "Gobo1" }, {} }, { { "Prism1" }, {} }, { { "Frost1" }, {} },
        { { "Fog1", "Haze1" }, {} } } };
    return a;
}
constexpr int dimmerParameter = 0, strobeParameter = 1;

bool isColour (const juce::String& a)
{
    return a.startsWith ("ColorAdd_") || a == "ColorRGB_Red" || a == "ColorRGB_Green" || a == "ColorRGB_Blue";
}
bool isPosition (const juce::String& a) { return a.startsWithIgnoreCase ("Pan") || a.startsWithIgnoreCase ("Tilt") || a.startsWithIgnoreCase ("Position"); }

juce::uint32 at (const ChannelFunction& f, double v)
{
    return f.from + (juce::uint32) std::llround (juce::jlimit (0.0, 1.0, v) * (double) (f.to - f.from));
}
double within (const ChannelFunction& f, juce::uint32 raw)
{
    return f.to > f.from ? juce::jlimit (0.0, 1.0, ((double) raw - (double) f.from) / (double) (f.to - f.from)) : 0.0;
}
/** Manche Lampen dimmen umgekehrt: Das physikalische Maximum liegt dann am unteren Ende. */
bool reversed (const ChannelFunction& f) { return f.physicalFrom > f.physicalTo; }
double level (const ChannelFunction& f, juce::uint32 raw) { const auto v = within (f, raw); return reversed (f) ? 1.0 - v : v; }
juce::uint32 atLevel (const ChannelFunction& f, double v)  { return at (f, reversed (f) ? 1.0 - v : v); }
}

const ChannelFunction* Channel::functionAt (juce::uint32 raw) const
{
    const ChannelFunction* found = nullptr;
    for (auto& f : functions)
        if (raw >= f.from && raw <= f.to && found == nullptr) found = &f;
    return found;
}

const ChannelFunction* Channel::find (const juce::StringArray& attributes) const
{
    for (auto& f : functions)
        if (attributes.contains (f.attribute)) return &f;
    return nullptr;
}

const ChannelFunction* Channel::findStrobe() const
{
    for (auto& f : functions)
        if (f.isStrobe() && (f.attribute.startsWith ("Shutter") || f.attribute == "StrobeFrequency" || f.attribute == "StrobeRate")) return &f;
    return nullptr;
}

void Mode::finish()
{
    footprint = 0;
    hasDimmer = hasColour = hasSoftDimmer = false;
    std::map<juce::String, int> used;
    for (auto& c : channels)
    {
        const auto base = c.functions.empty() || c.functions[0].attribute.isEmpty() ? "Kanal" + juce::String (c.offsets.empty() ? 0 : c.offsets[0]) : c.functions[0].attribute;
        const int n = ++used[base];
        c.key = n > 1 ? base + "#" + juce::String (n) : base;
        for (const int o : c.offsets) footprint = juce::jmax (footprint, o);
        for (auto& f : c.functions)
        {
            hasDimmer = hasDimmer || f.attribute == "Dimmer";
            hasColour = hasColour || isColour (f.attribute);
        }
    }
    for (auto& c : channels)
    {
        c.softDimmed = c.softDimmed || (! hasDimmer && ! c.functions.empty() && isColour (c.functions[0].attribute));
        hasSoftDimmer = hasSoftDimmer || c.softDimmed;
    }
}

std::shared_ptr<const Mode> FixtureType::findMode (const juce::String& wanted) const
{
    for (auto& m : modes)
        if (m->name == wanted) return m;
    return nullptr;
}

//==============================================================================
const std::vector<SlotFunction>& slotFunctions()
{
    static const std::vector<SlotFunction> list {
        { "Dimmer", "Dimmer" }, { "DimmerFine", "Dimmer fein" }, { "Shutter1Strobe", "Shutter / Strobe" },
        { "ColorAdd_R", "Rot" }, { "ColorAdd_G", "Grün" }, { "ColorAdd_B", "Blau" }, { "ColorAdd_W", "Weiß" }, { "ColorAdd_A", "Amber" }, { "ColorAdd_UV", "UV" },
        { "ColorSub_C", "Cyan" }, { "ColorSub_M", "Magenta" }, { "ColorSub_Y", "Gelb" },
        { "Pan", "Pan" }, { "PanFine", "Pan fein" }, { "Tilt", "Tilt" }, { "TiltFine", "Tilt fein" }, { "PositionMSpeed", "Pan/Tilt-Tempo" },
        { "Zoom", "Zoom" }, { "Focus1", "Fokus" }, { "Iris", "Iris" }, { "Color1", "Farbrad" }, { "Gobo1", "Gobo" }, { "Gobo1Pos", "Gobo-Drehung" },
        { "Prism1", "Prisma" }, { "Frost1", "Frost" }, { "Fog1", "Nebel" }, { "Fan1", "Lüfter" }, { "NoFeature", "Sonstiges" } };
    return list;
}

juce::String attributeLabel (const juce::String& attribute)
{
    for (auto& f : slotFunctions())
        if (attribute == f.key) return T8 (f.label);
    return attribute == "Shutter1" ? juce::String ("Shutter") : attribute == "ColorAdd_WW" ? T8 ("Warmweiß") : attribute == "ColorAdd_CW" ? T8 ("Kaltweiß")
         : attribute == "ColorAdd_GY" ? juce::String ("Lime") : attribute == "Haze1" ? juce::String ("Dunst") : attribute;
}

Mode modeFromSlots (const juce::String& name, const std::vector<Slot>& slots)
{
    Mode m;
    m.name = name;
    const auto label = [] (const juce::String& key) { return attributeLabel (key); };
    std::vector<juce::String> keys;
    for (size_t i = 0; i < slots.size(); ++i)
        if (! slots[i].function.endsWith ("Fine"))
        {
            Channel c;
            c.name = label (slots[i].function);
            c.offsets = { (int) i + 1 };
            c.standard = (juce::uint32) juce::jlimit (0, 255, slots[i].standard);
            m.channels.push_back (c);
            keys.push_back (slots[i].function);
        }
    // Feinkanäle gehören zum n-ten Hauptkanal gleicher Funktion; ohne Hauptkanal stehen sie für sich.
    std::map<juce::String, int> used;
    for (size_t i = 0; i < slots.size(); ++i)
        if (const auto& key = slots[i].function; key.endsWith ("Fine"))
        {
            const auto coarse = key.dropLastCharacters (4);
            int skip = used[key]++;
            bool attached = false;
            for (size_t k = 0; k < keys.size() && ! attached; ++k)
                if (keys[k] == coarse && skip-- == 0)
                {
                    m.channels[k].offsets.push_back ((int) i + 1);
                    m.channels[k].standard = m.channels[k].standard * 256u + (juce::uint32) juce::jlimit (0, 255, slots[i].standard);
                    attached = true;
                }
            if (! attached)
            {
                Channel c;
                c.name = label (key);
                c.offsets = { (int) i + 1 };
                c.standard = (juce::uint32) juce::jlimit (0, 255, slots[i].standard);
                m.channels.push_back (c);
                keys.push_back ("NoFeature");
            }
        }
    for (size_t k = 0; k < m.channels.size(); ++k)
    {
        auto& c = m.channels[k];
        c.open = c.standard;
        c.functions.push_back ({ keys[k], c.name, 0u, c.maximum() });
    }
    m.finish();
    return m;
}

std::vector<std::shared_ptr<const FixtureType>> builtInTypes()
{
    std::vector<std::shared_ptr<const FixtureType>> result;
    const auto add = [&result] (const char* key, const char* name, std::vector<Slot> slots)
    {
        auto t = std::make_shared<FixtureType>();
        t->key = juce::String ("builtin:") + key;
        t->manufacturer = "Allgemein";
        t->name = T8 (name);
        t->modes.push_back (std::make_shared<Mode> (modeFromSlots (juce::String (slots.size()) + (slots.size() == 1 ? " Kanal" : T8 (" Kanäle")), slots)));
        t->slots = std::move (slots);
        result.push_back (t);
    };
    const Slot d { "Dimmer" }, s { "Shutter1Strobe" }, r { "ColorAdd_R" }, g { "ColorAdd_G" }, b { "ColorAdd_B" }, w { "ColorAdd_W" }, a { "ColorAdd_A" }, u { "ColorAdd_UV" };
    add ("dimmer", "Dimmer", { d });
    add ("rgb", "RGB", { r, g, b });
    add ("rgbw", "RGBW", { r, g, b, w });
    add ("rgbwau", "RGBWA+UV", { r, g, b, w, a, u });
    add ("drgb", "Dimmer + RGB", { d, r, g, b });
    add ("drgbw", "Dimmer + RGBW", { d, r, g, b, w });
    add ("dsrgbw", "Dimmer + Strobe + RGBW", { d, s, r, g, b, w });
    add ("fog", "Nebel", { { "Fog1" } });
    return result;
}

juce::var typeToVar (const FixtureType& t)
{
    auto* o = new juce::DynamicObject();
    juce::var result (o);
    o->setProperty ("key", t.key);
    o->setProperty ("hersteller", t.manufacturer);
    o->setProperty ("name", t.name);
    o->setProperty ("modus", t.modes.empty() ? juce::String() : t.modes[0]->name);
    juce::Array<juce::var> list;
    for (auto& s : t.slots)
    {
        auto* c = new juce::DynamicObject();
        c->setProperty ("funktion", s.function);
        c->setProperty ("standard", s.standard);
        list.add (juce::var (c));
    }
    o->setProperty ("kanaele", list);
    return result;
}

std::shared_ptr<const FixtureType> typeFromVar (const juce::var& v)
{
    const auto* list = v["kanaele"].getArray();
    const auto key = v["key"].toString();
    if (list == nullptr || list->isEmpty() || list->size() > 512 || ! key.startsWith ("eigen:")) return nullptr;
    auto t = std::make_shared<FixtureType>();
    t->key = key;
    t->manufacturer = v["hersteller"].toString();
    t->name = v["name"].toString();
    for (auto& c : *list) t->slots.push_back ({ c["funktion"].toString(), juce::jlimit (0, 255, (int) c["standard"]) });
    t->modes.push_back (std::make_shared<Mode> (modeFromSlots (v["modus"].toString(), t->slots)));
    return t;
}

//==============================================================================
void Fixture::reset()
{
    values.clear();
    virtualDimmer = 0.0;
    if (mode != nullptr)
        for (auto& c : mode->channels) values.push_back (c.open);
    touched.assign (values.size(), {});
    dimmerTouched = {};
}

void Fixture::release()
{
    for (auto& t : touched) t = {};
    dimmerTouched = {};
}

void Fixture::touch (const std::vector<int>& channels, int preset)
{
    for (const int i : channels)
        if (i < 0) dimmerTouched = Touch { Touch::hand, preset, {}, nullptr, 0.0 };
        else if (i < (int) touched.size()) touched[(size_t) i] = Touch { Touch::hand, preset, {}, nullptr, 0.0 };
}

bool Fixture::isTouched() const
{
    return dimmerTouched.state == Touch::hand || std::any_of (touched.begin(), touched.end(), [] (auto& t) { return t.state == Touch::hand; });
}

bool Fixture::isAnimated() const
{
    return dimmerTouched.wave != nullptr || std::any_of (touched.begin(), touched.end(), [] (auto& t) { return t.wave != nullptr; });
}

bool fades (const juce::String& a)
{
    for (auto* prefix : { "Dimmer", "ColorAdd_", "ColorSub_", "ColorRGB_", "CTO", "CTC", "CTB" })
        if (a.startsWith (prefix)) return true;
    for (auto* exact : { "Pan", "Tilt", "Zoom", "Focus1", "Focus2", "Iris" })
        if (a == exact) return true;
    return false;
}

bool isDimmerValue (const Channel& c, juce::uint32 raw)
{
    const auto* d = c.find ({ "Dimmer" });
    return d != nullptr && raw >= d->from && raw <= d->to;
}
double dimmerLevel (const Channel& c, juce::uint32 raw)
{
    const auto* d = c.find ({ "Dimmer" });
    return d != nullptr ? level (*d, raw) : 0.0;
}
juce::uint32 dimmerRaw (const Channel& c, double v)
{
    const auto* d = c.find ({ "Dimmer" });
    return d != nullptr ? atLevel (*d, v) : 0u;
}

std::vector<int> channelsFor (const Fixture& f, int p)
{
    std::vector<int> result;
    if (f.mode == nullptr || ! juce::isPositiveAndBelow (p, (int) lightParameters.size())) return result;
    if (p == dimmerParameter && f.mode->hasSoftDimmer) result.push_back (-1);
    const auto& a = parameterAttributes()[(size_t) p];
    for (const bool inverse : { false, true })
    {
        for (size_t i = 0; i < f.mode->channels.size(); ++i)
            if (const auto& c = f.mode->channels[i]; (p == strobeParameter ? c.findStrobe() : c.find (inverse ? a.inverse : a.direct)) != nullptr) result.push_back ((int) i);
        if (! result.empty()) break;
    }
    return result;
}

bool supports (const Fixture& f, int p) { return getParameter (f, p).has_value(); }

std::optional<double> getParameter (const Fixture& f, int p)
{
    if (f.mode == nullptr || ! juce::isPositiveAndBelow (p, (int) lightParameters.size())) return {};
    const auto& a = parameterAttributes()[(size_t) p];
    if (p == dimmerParameter && ! f.mode->hasDimmer)
        return f.mode->hasSoftDimmer ? std::optional<double> (f.virtualDimmer) : std::nullopt;
    for (const bool inverse : { false, true })
        for (size_t i = 0; i < f.mode->channels.size() && i < f.values.size(); ++i)
        {
            const auto& c = f.mode->channels[i];
            const auto* fn = p == strobeParameter ? c.findStrobe() : c.find (inverse ? a.inverse : a.direct);
            if (fn == nullptr) continue;
            const auto raw = f.values[i];
            const bool active = raw >= fn->from && raw <= fn->to;
            if (p == strobeParameter) return ! active || raw == c.open ? 0.0 : within (*fn, raw);
            const auto v = active ? (p == dimmerParameter ? level (*fn, raw) : within (*fn, raw)) : 0.0;
            return inverse ? 1.0 - v : v;
        }
    return {};
}

bool setParameter (Fixture& f, int p, double v)
{
    if (f.mode == nullptr || ! juce::isPositiveAndBelow (p, (int) lightParameters.size())) return false;
    bool done = false;
    if (p == dimmerParameter && f.mode->hasSoftDimmer)      // zusätzlich zu echten Dimmerkanälen anderer Teile der Lampe
    {
        f.virtualDimmer = juce::jlimit (0.0, 1.0, v);
        done = true;
    }
    const auto& a = parameterAttributes()[(size_t) p];
    for (const bool inverse : { false, true })
    {
        for (size_t i = 0; i < f.mode->channels.size() && i < f.values.size(); ++i)
        {
            const auto& c = f.mode->channels[i];
            const auto* fn = p == strobeParameter ? c.findStrobe() : c.find (inverse ? a.inverse : a.direct);
            if (fn == nullptr) continue;
            f.values[i] = p == strobeParameter ? (v <= 0.0 ? c.open : at (*fn, v))
                        : p == dimmerParameter ? atLevel (*fn, v) : v <= 0.0 && ! inverse && (c.standard < fn->from || c.standard > fn->to) ? c.standard     // Prisma, Frost: null heißt "nicht im Strahl"
                        : at (*fn, inverse ? 1.0 - v : v);
            done = true;
        }
        if (done) break;
    }
    return done;
}

void render (const Fixture& f, const RenderOptions& o, Universe& out)
{
    if (f.mode == nullptr || f.values.size() != f.mode->channels.size()) return;
    const auto& mode = *f.mode;
    const double master = o.blackout ? 0.0 : juce::jlimit (0.0, 1.0, o.master);

    for (size_t i = 0; i < mode.channels.size(); ++i)
    {
        const auto& c = mode.channels[i];
        auto raw = f.values[i];
        if (f.highlight)
        {
            if (const auto* d = c.find ({ "Dimmer" }))                                             raw = atLevel (*d, 1.0);
            else if (! c.functions.empty() && isColour (c.functions[0].attribute))                 raw = c.functions[0].to;
            else if (! c.functions.empty() && c.functions[0].attribute.startsWith ("ColorSub_"))   raw = c.functions[0].from;
            else if (c.findStrobe() != nullptr)                                                    raw = c.open;
        }
        const auto* fn = c.functionAt (raw);
        if (! o.strobe && fn != nullptr && fn->isStrobe() && raw != c.open)
            fn = c.functionAt (raw = c.open);

        if (const auto* d = c.find ({ "Dimmer" }))
        {
            if (fn == d)              raw = atLevel (*d, level (*d, raw) * master);
            else if (master <= 0.0)   raw = atLevel (*d, 0.0);
        }
        else if (const auto colour = std::find_if (c.functions.begin(), c.functions.end(), [] (auto& x) { return isColour (x.attribute); }); colour != c.functions.end())
        {
            // Auch bei echtem Dimmer, denn er muss nicht für alle Teile der Lampe gelten. Der unterste Farbbereich beginnt bei dunkel.
            if (o.blackout) raw = colour->from;
            else if (c.softDimmed && fn != nullptr && isColour (fn->attribute)) raw = at (*fn, within (*fn, raw) * master * (f.highlight ? 1.0 : f.virtualDimmer));
        }
        // Ohne Dimmer könnte jeder Kanal Licht machen (Laser, Farbprogramme): Bei Blackout alles auf null, nur nicht die Position.
        else if (o.blackout && ! mode.hasDimmer && (fn == nullptr || ! isPosition (fn->attribute)))
            raw = 0;

        if (fn != nullptr && ((f.invertPan && fn->attribute == "Pan") || (f.invertTilt && fn->attribute == "Tilt")))
            raw = fn->from + (fn->to - raw);

        const int bytes = (int) c.offsets.size();
        for (int b = 0; b < bytes; ++b)
            if (const int index = f.address + c.offsets[(size_t) b] - 2; juce::isPositiveAndBelow (index, 512))
                out[(size_t) index] = (juce::uint8) (raw >> (8 * (bytes - 1 - b)));
    }
}
}
