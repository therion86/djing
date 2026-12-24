#include "Fixture.h"
#include "core/Text.h"
#include <algorithm>
#include <cmath>
#include <map>

// grandMA2-Fixtures: .xml aus dem Export, .xmlp aus der Bibliothek des Pults (dasselbe XML, mit gzip gepackt).
// Eine Datei enthält genau einen Modus. Werte in min_dmx_24 sind auf 24 Bit gerechnet, default auf die Auflösung des Kanals.
namespace dj::light
{
namespace
{
/** MA-Namen in GDTF-Namen übersetzen. Unbekanntes bleibt, wie es ist, und ist über die Kanalliste bedienbar. */
juce::String translate (const juce::String& ma, bool reversed, bool cmyEmulation)
{
    static const std::map<juce::String, juce::String> names {
        { "DIM", "Dimmer" }, { "SHUTTER", "Shutter1" }, { "STROBE", "Shutter1Strobe" }, { "STROBE_RATIO", "StrobeRatio" },
        { "COLORRGB1", "ColorAdd_R" }, { "COLORRGB2", "ColorAdd_G" }, { "COLORRGB3", "ColorAdd_B" }, { "COLORRGB4", "ColorAdd_A" }, { "COLORRGB5", "ColorAdd_W" },
        { "COLORRGB6", "ColorAdd_WW" }, { "COLORRGB7", "ColorAdd_CW" }, { "COLORRGB15", "ColorAdd_UV" }, { "COLORRGB19", "ColorAdd_GY" },
        { "PAN", "Pan" }, { "TILT", "Tilt" }, { "POSITIONMSPEED", "PositionMSpeed" }, { "POSITIONMSPEEDTRACK", "PositionMSpeed" },
        { "ZOOM", "Zoom" }, { "FOCUS", "Focus1" }, { "IRIS", "Iris" }, { "COLOR1", "Color1" }, { "GOBO1", "Gobo1" }, { "GOBO1_POS", "Gobo1Pos" },
        { "PRISMA1", "Prism1" }, { "FROST", "Frost1" }, { "FOG", "Fog1" }, { "HAZE", "Haze1" }, { "FANSPEED", "Fan1" }, { "FANS", "Fan1" },
        { "NOFEATURE", "NoFeature" }, { "DUMMY", "NoFeature" }, { "RESERVED", "NoFeature" }, { "UNKNOWN", "NoFeature" } };
    static const std::map<juce::String, juce::String> subtractive {
        { "COLORRGB1", "ColorSub_C" }, { "COLORRGB2", "ColorSub_M" }, { "COLORRGB3", "ColorSub_Y" } };
    static const std::map<juce::String, juce::String> emulated {
        { "COLORRGB12", "ColorSub_C" }, { "COLORRGB13", "ColorSub_M" }, { "COLORRGB14", "ColorSub_Y" } };
    const auto lookup = [&ma] (auto& map) { const auto i = map.find (ma); return i != map.end() ? i->second : juce::String(); };
    if (reversed)      if (const auto s = lookup (subtractive); s.isNotEmpty()) return s;
    if (cmyEmulation)  if (const auto s = lookup (emulated); s.isNotEmpty()) return s;
    if (const auto s = lookup (names); s.isNotEmpty()) return s;
    if (ma.startsWith ("COLORRGB")) return "ColorAdd_" + ma.substring (8);              // weitere LED-Farben
    if (ma.startsWith ("STROBE_"))  return "Shutter1Strobe_" + ma.substring (7);        // Puls, Zufall und so weiter
    return ma;
}

juce::uint32 scaled (juce::int64 v, int bits, int bytes)
{
    v = juce::jlimit ((juce::int64) 0, ((juce::int64) 1 << bits) - 1, v);
    const int shift = 8 * bytes - bits;
    return (juce::uint32) (shift >= 0 ? v << shift : v >> -shift);
}

/** Obergrenzen sind einschließlich: beim Vergröbern abschneiden, beim Verfeinern mit Einsen auffüllen. */
juce::uint32 scaledEnd (juce::int64 v, int bits, int bytes)
{
    const int shift = 8 * bytes - bits;
    return scaled (v, bits, bytes) | (shift > 0 ? (juce::uint32) (((juce::int64) 1 << shift) - 1) : 0u);
}

juce::String text (const juce::XmlElement& parent, const char* tag)
{
    const auto* e = parent.getChildByName (tag);
    return e != nullptr ? e->getAllSubText().trim() : juce::String();
}

struct Module { std::vector<Channel> channels; bool virtualDimmer = false; };

Module readModule (const juce::XmlElement& x, const std::map<juce::String, int>& defaults)
{
    Module result;
    bool emulation[3] {};
    for (auto* c : x.getChildWithTagNameIterator ("ChannelType"))
        for (int i = 0; i < 3; ++i)
            emulation[i] = emulation[i] || c->getStringAttribute ("attribute") == "COLORRGB" + juce::String (12 + i);
    const bool cmy = emulation[0] && emulation[1] && emulation[2];

    for (auto* cx : x.getChildWithTagNameIterator ("ChannelType"))
    {
        const auto attribute = cx->getStringAttribute ("attribute").toUpperCase();
        Channel c;
        for (auto* part : { "coarse", "fine", "ultra" })
            if (const int o = cx->getIntAttribute (part); o > 0) c.offsets.push_back (o);
        if (c.offsets.empty())
        {
            result.virtualDimmer = result.virtualDimmer || attribute == "DIM";       // Pult rechnet den Dimmer in die Farben
            continue;
        }
        const int bytes = (int) c.offsets.size();
        c.standard = (juce::uint32) juce::jlimit (0.0, (double) c.maximum(), std::floor (cx->getDoubleAttribute ("default", 0.0) + 0.5));

        // Funktionen können vom Wert eines anderen Kanals abhängen. Es gilt die Fassung zu dessen Standardwert.
        const auto controller = cx->getStringAttribute ("mode").toUpperCase();
        const auto known = defaults.find (controller);
        const int controlValue = known != defaults.end() ? known->second : 0;
        struct Set { juce::String name; juce::uint32 from; bool strobe; };
        std::vector<Set> sets;
        juce::String label;
        for (auto* fx : cx->getChildWithTagNameIterator ("ChannelFunction"))
        {
            if (controller.isNotEmpty() && (controlValue < fx->getIntAttribute ("mode_dmx_start", 0) || controlValue > fx->getIntAttribute ("mode_dmx_end", 255))) continue;
            ChannelFunction f;
            f.physicalFrom = fx->getDoubleAttribute ("physfrom", 0.0);
            f.physicalTo = fx->getDoubleAttribute ("physto", 1.0);
            const auto ma = fx->getStringAttribute ("subattribute", fx->getStringAttribute ("attribute", attribute)).toUpperCase();
            f.attribute = translate (ma, f.physicalFrom > f.physicalTo, cmy);
            f.name = fx->getStringAttribute ("name", fx->getStringAttribute ("subattribute_user_name", attributeLabel (f.attribute)));
            // Von Hand gebaute Fixtures benutzen Amber gern für Weiß und vermerken das in Name oder Farbe.
            if (f.attribute == "ColorAdd_A" && (f.name.containsIgnoreCase ("white") || cx->getStringAttribute ("color").equalsIgnoreCase ("ffffff"))) f.attribute = "ColorAdd_W";
            const bool fine24 = fx->hasAttribute ("min_dmx_24");
            const int bits = fine24 ? 24 : 8 * bytes;                   // sehr alte Dateien: Auflösung des Kanals
            auto low = fx->getStringAttribute (fine24 ? "min_dmx_24" : "min_dmx", "0").getLargeIntValue();
            auto high = fx->hasAttribute (fine24 ? "max_dmx_24" : "max_dmx") ? fx->getStringAttribute (fine24 ? "max_dmx_24" : "max_dmx").getLargeIntValue() : ((juce::int64) 1 << bits) - 1;
            if (low > high) { std::swap (low, high); std::swap (f.physicalFrom, f.physicalTo); }
            f.from = scaled (low, bits, bytes);
            f.to = scaledEnd (high, bits, bytes);
            if (label.isEmpty() && f.attribute != "NoFeature") label = attributeLabel (f.attribute);
            for (auto* s : fx->getChildWithTagNameIterator ("ChannelSet"))
                sets.push_back ({ s->getStringAttribute ("name"), juce::jlimit (f.from, f.to, (juce::uint32) juce::jlimit ((juce::int64) 0, (juce::int64) c.maximum(), s->getStringAttribute ("from_dmx", "0").getLargeIntValue())), f.isStrobe() });
            c.functions.push_back (std::move (f));
        }
        if (c.functions.empty())
        {
            const auto a = translate (attribute, false, cmy);
            c.functions.push_back ({ a, attributeLabel (a), 0u, c.maximum() });
        }
        std::stable_sort (c.functions.begin(), c.functions.end(), [] (auto& a, auto& b) { return a.from < b.from; });
        c.name = label.isNotEmpty() ? label : attributeLabel (translate (attribute, false, cmy));
        c.open = c.standard;
        if (c.findStrobe() != nullptr && c.find ({ "Dimmer" }) == nullptr)
            for (auto& s : sets)
                if (! s.strobe && s.name.trim().startsWithIgnoreCase ("open")) { c.open = s.from; break; }
        result.channels.push_back (std::move (c));
    }
    // Nur ein Tastverhältnis und kein Shutter: Dann ist es das, womit diese Lampe blitzt.
    const bool strobes = std::any_of (result.channels.begin(), result.channels.end(), [] (auto& c) { return c.find ({ "Shutter1Strobe" }) != nullptr; });
    for (auto& c : result.channels)
        for (auto& f : c.functions)
            if (! strobes && f.attribute == "StrobeRatio") f.attribute = "Shutter1Strobe";
    for (auto& c : result.channels)
        c.softDimmed = result.virtualDimmer && ! c.functions.empty() && c.functions[0].attribute.startsWith ("ColorAdd_");
    return result;
}
}

std::shared_ptr<const FixtureType> parseMa (const juce::String& source, juce::String& error)
{
    const auto xml = juce::parseXML (source);
    if (xml == nullptr)
    {
        error = "Die XML-Datei ist nicht lesbar.";
        return nullptr;
    }
    if (xml->hasTagName ("GMA3"))
    {
        error = T8 ("Das ist ein grandMA3-Fixture. Bitte in grandMA3 als GDTF exportieren und die GDTF-Datei importieren.");
        return nullptr;
    }
    const auto* x = xml->getChildByName ("FixtureType");
    const auto* modules = x != nullptr ? x->getChildByName ("Modules") : nullptr;
    if (! xml->hasTagName ("MA") || modules == nullptr)
    {
        error = T8 ("Die XML-Datei enthält kein grandMA2-Fixture.");
        return nullptr;
    }

    std::map<juce::String, int> defaults;           // in 8 Bit, wie mode_dmx_start
    bool parts = false;
    for (auto* m : modules->getChildWithTagNameIterator ("Module"))
        for (auto* c : m->getChildWithTagNameIterator ("ChannelType"))
        {
            const int bytes = 1 + (c->getIntAttribute ("fine") > 0 ? 1 : 0) + (c->getIntAttribute ("ultra") > 0 ? 1 : 0);
            defaults.try_emplace (c->getStringAttribute ("attribute").toUpperCase(), juce::jlimit (0, 255, (int) (c->getDoubleAttribute ("default", 0.0) / std::pow (256.0, bytes - 1))));
            parts = parts || c->getIntAttribute ("part", 1) > 1;
        }
    if (parts)
    {
        error = T8 ("Dieses Fixture braucht mehrere Startadressen, das wird nicht unterstützt.");
        return nullptr;
    }
    std::vector<Module> read;
    for (auto* m : modules->getChildWithTagNameIterator ("Module")) read.push_back (readModule (*m, defaults));

    auto t = std::make_shared<FixtureType>();
    const auto name = x->getStringAttribute ("name").trim(), mode = x->getStringAttribute ("mode").trim();
    t->manufacturer = text (*x, "manufacturer");
    t->name = (name.isEmpty() ? juce::String ("Unbenannt") : name) + (mode.isEmpty() ? juce::String() : " (" + mode + ")");
    t->key = "ma2:" + (t->manufacturer + "/" + name + "/" + mode).toLowerCase();

    Mode m;
    const auto place = [&] (int module, int start, int number)
    {
        if (! juce::isPositiveAndBelow (module, (int) read.size())) return;
        for (auto c : read[(size_t) module].channels)
        {
            for (auto& o : c.offsets) o += start - 1;
            if (number > 0) c.name << " " << number;
            m.channels.push_back (std::move (c));
        }
    };
    if (const auto* list = x->getChildByName ("Instances"); list != nullptr && list->getChildByName ("Instance") != nullptr)
    {
        std::map<int, int> total, count;
        for (auto* i : list->getChildWithTagNameIterator ("Instance")) ++total[i->getIntAttribute ("module_index")];
        for (auto* i : list->getChildWithTagNameIterator ("Instance"))
        {
            const int index = i->getIntAttribute ("module_index");
            place (index, juce::jmax (1, i->getIntAttribute ("patch", 1)), total[index] > 1 ? ++count[index] : 0);
        }
    }
    else
        for (int i = 0; i < (int) read.size(); ++i) place (i, 1, 0);
    m.finish();
    if (m.footprint < 1 || m.footprint > 512)
    {
        error = T8 ("Das Fixture hat keine oder zu viele DMX-Kanäle.");
        return nullptr;
    }
    m.name = juce::String (m.footprint) + (m.footprint == 1 ? " Kanal" : T8 (" Kanäle"));
    t->modes.push_back (std::make_shared<Mode> (std::move (m)));
    return t;
}

std::shared_ptr<const FixtureType> readMa (const juce::File& file, juce::String& error)
{
    constexpr juce::int64 limit = 32 * 1024 * 1024;
    juce::MemoryBlock data;
    juce::FileInputStream in (file);
    if (in.openedOk())
    {
        const bool packed = (juce::uint8) in.readByte() == 0x1f && (juce::uint8) in.readByte() == 0x8b;
        in.setPosition (0);
        if (packed)
            juce::GZIPDecompressorInputStream (&in, false, juce::GZIPDecompressorInputStream::gzipFormat).readIntoMemoryBlock (data, limit);
        else
            in.readIntoMemoryBlock (data, limit);
    }
    // Vor dem XML steht in .xmlp ein kurzer Kopf ("MA DATA").
    const auto* bytes = static_cast<const char*> (data.getData());
    // Nicht nur nach "<" suchen: Die Dateigröße im Kopf kann dasselbe Byte enthalten.
    const auto begins = [&] (size_t at) { return at + 3 <= data.getSize() && bytes[at] == '<' && (std::memcmp (bytes + at + 1, "?x", 2) == 0 || std::memcmp (bytes + at + 1, "MA", 2) == 0 || std::memcmp (bytes + at + 1, "GM", 2) == 0); };
    size_t start = 0;
    while (start < data.getSize() && start < 64 && ! begins (start)) ++start;
    if (start >= data.getSize() || ! begins (start))
    {
        error = "Die Datei ist kein lesbares MA-Fixture.";
        return nullptr;
    }
    const auto t = parseMa (juce::String::fromUTF8 (bytes + start, (int) (data.getSize() - start)), error);
    if (t == nullptr) return nullptr;
    auto copy = std::make_shared<FixtureType> (*t);
    copy->file = file;
    return copy;
}

std::shared_ptr<const FixtureType> readFixtureFile (const juce::File& file, juce::String& error)
{
    return file.hasFileExtension ("gdtf") ? readGdtf (file, error) : readMa (file, error);
}

juce::File findMaLibrary()
{
    const auto root = juce::File::getSpecialLocation (juce::File::commonApplicationDataDirectory).getChildFile ("MA Lighting Technologies/grandma");
    juce::File best;
    for (const auto& f : root.findChildFiles (juce::File::findDirectories, false, "gma2_V_*"))
        if (f.getChildFile ("library").isDirectory() && (best == juce::File() || f.getFileName().compareNatural (best.getParentDirectory().getFileName()) > 0))
            best = f.getChildFile ("library");
    return best;
}
}
