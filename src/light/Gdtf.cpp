#include "Fixture.h"
#include "core/Text.h"
#include <algorithm>
#include <map>

// GDTF (DIN SPEC 15800): Zip-Datei mit einer description.xml. Gelesen werden Modi, Kanäle und Kanalfunktionen,
// nicht die 3D-Modelle, Gobo-Bilder und Beziehungen zwischen Kanälen.
namespace dj::light
{
namespace
{
/** DMX-Wert "Wert/Bytes" in der Auflösung des Kanals. Ohne Zusatz wird gespiegelt, mit "s" verschoben. */
juce::uint32 dmxValue (const juce::String& text, int bytes, juce::uint32 fallback)
{
    if (! text.containsAnyOf ("0123456789")) return fallback;
    const auto value = (juce::uint64) juce::jmax ((juce::int64) 0, text.upToFirstOccurrenceOf ("/", false, false).trim().getLargeIntValue());
    const auto rest = text.fromFirstOccurrenceOf ("/", false, false).trim();
    const int given = juce::jlimit (1, 4, rest.isEmpty() ? 1 : rest.getIntValue());
    const auto top = [] (int n) { return (juce::uint64 (1) << (8 * n)) - 1; };
    const auto v = juce::jmin (value, top (given));
    if (rest.endsWithIgnoreCase ("s"))
        return (juce::uint32) (bytes >= given ? v << (8 * (bytes - given)) : v >> (8 * (given - bytes)));
    // Spiegeln: 0x80 wird zu 0x8080, 0xff zu 0xffff
    juce::uint64 result = 0;
    for (int b = 0; b < bytes; ++b)
        result = (result << 8) | ((v >> (8 * (given - 1 - b % given))) & 0xff);
    return (juce::uint32) result;
}

using Breaks = std::map<int, int>;              // DMX-Break -> Versatz der Adressen
struct Instance { Breaks offsets; int overwrite = 1; };
using Instances = std::map<juce::String, std::vector<Instance>>;

/** Sammelt, wie oft und mit welchem Versatz jede Geometrie im Modus vorkommt (z. B. die Pixel einer Leiste). */
void collect (const juce::XmlElement& geometry, const juce::XmlElement& roots, const Instance& here, Instances& found, int depth)
{
    if (depth > 32) return;
    found[geometry.getStringAttribute ("Name")].push_back (here);
    for (auto* child : geometry.getChildIterator())
    {
        if (! child->hasTagName ("GeometryReference"))
        {
            if (child->hasAttribute ("Name")) collect (*child, roots, here, found, depth + 1);
            continue;
        }
        auto next = here;
        for (auto* b : child->getChildWithTagNameIterator ("Break"))
        {
            const int number = b->getIntAttribute ("DMXBreak", 1);
            // DMXOffset ist eine Adresse, geschrieben als Zahl oder "Universum.Adresse"
            next.offsets[number] = here.offsets.contains (number) ? here.offsets.at (number) : 0;
            next.offsets[number] += juce::jmax (1, b->getStringAttribute ("DMXOffset", "1").fromLastOccurrenceOf (".", false, false).getIntValue()) - 1;
            next.overwrite = number;
        }
        if (auto* target = roots.getChildByAttribute ("Name", child->getStringAttribute ("Geometry")))
            collect (*target, roots, next, found, depth + 1);
    }
}

struct SetRange { juce::String name; juce::uint32 from; };

/** Wert, bei dem der Shutter offen ist: erst nach Namen suchen, sonst gilt der Standardwert. */
juce::uint32 openValue (const Channel& c, const std::vector<std::vector<SetRange>>& sets)
{
    if (c.findStrobe() == nullptr || c.find ({ "Dimmer" }) != nullptr) return c.standard;
    for (size_t i = 0; i < c.functions.size(); ++i)
        if (! c.functions[i].isStrobe())
            for (auto& s : sets[i])
                if (s.name.containsIgnoreCase ("open") || s.name.containsIgnoreCase ("offen")) return s.from;
    for (auto& f : c.functions)
        if (! f.isStrobe() && (f.name.containsIgnoreCase ("open") || f.name.containsIgnoreCase ("offen"))) return f.from;
    return c.standard;
}

/** false: nutzt mehrere getrennte Startadressen, das kann der Patch nicht abbilden. */
bool readChannel (const juce::XmlElement& x, const Instances& instances, std::vector<Channel>& out)
{
    juce::StringArray numbers;
    numbers.addTokens (x.getStringAttribute ("Offset"), ",", {});
    Channel base;
    for (auto& n : numbers)
        if (n.trim().getIntValue() > 0) base.offsets.push_back (n.trim().getIntValue());
    if (base.offsets.empty()) return true;      // virtueller Kanal ohne DMX-Adresse
    if (base.offsets.size() > 4) base.offsets.resize (4);
    const int bytes = (int) base.offsets.size();

    struct Read { ChannelFunction f; std::vector<SetRange> sets; juce::String id, standard; };
    std::vector<Read> functions;
    for (auto* logical : x.getChildWithTagNameIterator ("LogicalChannel"))
        for (auto* fx : logical->getChildWithTagNameIterator ("ChannelFunction"))
        {
            Read r;
            r.f.attribute = fx->getStringAttribute ("Attribute", logical->getStringAttribute ("Attribute"));
            r.f.name = fx->getStringAttribute ("Name", r.f.attribute);
            r.f.from = dmxValue (fx->getStringAttribute ("DMXFrom"), bytes, 0);
            r.f.physicalFrom = fx->getDoubleAttribute ("PhysicalFrom", 0.0);
            r.f.physicalTo = fx->getDoubleAttribute ("PhysicalTo", 1.0);
            r.id = x.getStringAttribute ("Geometry") + "_" + logical->getStringAttribute ("Attribute") + "." + logical->getStringAttribute ("Attribute") + "." + r.f.name;
            r.standard = fx->getStringAttribute ("Default");
            for (auto* s : fx->getChildWithTagNameIterator ("ChannelSet"))
                r.sets.push_back ({ s->getStringAttribute ("Name"), dmxValue (s->getStringAttribute ("DMXFrom"), bytes, r.f.from) });
            functions.push_back (std::move (r));
        }

    // Standardwert: bis GDTF 1.0 am Kanal, seitdem an der ersten bzw. der genannten Kanalfunktion
    auto standard = x.getStringAttribute ("Default");
    const auto initial = x.getStringAttribute ("InitialFunction");
    for (auto& r : functions)
        if (standard.isEmpty() && initial.isNotEmpty() && r.id == initial) standard = r.standard;
    if (standard.isEmpty() && ! functions.empty()) standard = functions[0].standard;
    base.standard = dmxValue (standard, bytes, 0);

    std::stable_sort (functions.begin(), functions.end(), [] (auto& a, auto& b) { return a.f.from < b.f.from; });
    std::vector<std::vector<SetRange>> sets;
    for (size_t i = 0; i < functions.size(); ++i)
    {
        functions[i].f.to = base.maximum();
        for (size_t k = i + 1; k < functions.size(); ++k)
            if (functions[k].f.from > functions[i].f.from) { functions[i].f.to = functions[k].f.from - 1; break; }
        base.functions.push_back (functions[i].f);
        sets.push_back (functions[i].sets);
    }
    base.name = base.functions.empty() ? T8 ("Kanal ") + juce::String (base.offsets[0]) : attributeLabel (base.functions[0].attribute);
    base.open = openValue (base, sets);

    const auto geometry = x.getStringAttribute ("Geometry");
    const auto found = instances.find (geometry);
    const auto places = found != instances.end() ? found->second : std::vector<Instance> { Instance {} };
    for (size_t n = 0; n < places.size(); ++n)
    {
        const auto text = x.getStringAttribute ("DMXBreak", "1");
        const int number = text.equalsIgnoreCase ("Overwrite") ? places[n].overwrite : juce::jmax (1, text.getIntValue());
        if (number != 1) return false;
        auto c = base;
        const int shift = places[n].offsets.contains (number) ? places[n].offsets.at (number) : 0;
        for (auto& o : c.offsets) o += shift;
        if (places.size() > 1) c.name << " " << (int) (n + 1);
        out.push_back (std::move (c));
    }
    return true;
}
}

std::shared_ptr<const FixtureType> parseGdtf (const juce::String& text, juce::String& error)
{
    const auto xml = juce::parseXML (text);
    const auto* x = xml != nullptr ? xml->getChildByName ("FixtureType") : nullptr;
    if (x == nullptr || ! xml->hasTagName ("GDTF"))
    {
        error = T8 ("Die Beschreibung in der GDTF-Datei ist nicht lesbar.");
        return nullptr;
    }
    auto t = std::make_shared<FixtureType>();
    t->manufacturer = x->getStringAttribute ("Manufacturer");
    t->name = x->getStringAttribute ("LongName", x->getStringAttribute ("Name"));
    if (t->name.isEmpty()) t->name = x->getStringAttribute ("Name", "Unbenannt");
    const auto id = x->getStringAttribute ("FixtureTypeID").retainCharacters ("0123456789abcdefABCDEF-").toUpperCase();
    t->key = "gdtf:" + (id.isNotEmpty() ? id : t->manufacturer + "/" + t->name);

    const juce::XmlElement none ("Geometries");
    const auto* roots = x->getChildByName ("Geometries");
    if (roots == nullptr) roots = &none;
    if (const auto* modes = x->getChildByName ("DMXModes"))
        for (auto* mx : modes->getChildWithTagNameIterator ("DMXMode"))
        {
            Mode m;
            m.name = mx->getStringAttribute ("Name");
            Instances instances;
            if (const auto* root = roots->getChildByAttribute ("Name", mx->getStringAttribute ("Geometry")))
                collect (*root, *roots, {}, instances, 0);
            bool usable = true;
            if (const auto* channels = mx->getChildByName ("DMXChannels"))
                for (auto* cx : channels->getChildWithTagNameIterator ("DMXChannel"))
                    usable = usable && readChannel (*cx, instances, m.channels);
            m.finish();
            if (! usable)
                t->notes.add ("Modus \"" + m.name + T8 ("\" braucht mehrere Startadressen und wird nicht unterstützt."));
            else if (m.footprint < 1 || m.footprint > 512)
                t->notes.add ("Modus \"" + m.name + T8 ("\" hat keine oder zu viele DMX-Kanäle."));
            else
                t->modes.push_back (std::make_shared<Mode> (std::move (m)));
        }
    if (t->modes.empty())
    {
        error = t->notes.isEmpty() ? T8 ("Die GDTF-Datei enthält keinen DMX-Modus.") : t->notes.joinIntoString (" ");
        return nullptr;
    }
    return t;
}

std::shared_ptr<const FixtureType> readGdtf (const juce::File& file, juce::String& error)
{
    juce::ZipFile zip (file);
    const int index = zip.getIndexOfFileName ("description.xml", true);
    if (index < 0)
    {
        error = T8 ("Das ist keine lesbare GDTF-Datei: ") + file.getFileName();
        return nullptr;
    }
    constexpr juce::int64 limit = 64 * 1024 * 1024;
    const std::unique_ptr<juce::InputStream> stream (zip.createStreamForEntry (index));
    juce::MemoryBlock data;
    if (stream == nullptr || zip.getEntry (index)->uncompressedSize > limit || stream->readIntoMemoryBlock (data, limit) == 0)
    {
        error = T8 ("Die GDTF-Datei ist beschädigt: ") + file.getFileName();
        return nullptr;
    }
    auto t = parseGdtf (data.toString(), error);
    if (t == nullptr) return nullptr;
    auto copy = std::make_shared<FixtureType> (*t);
    copy->file = file;
    return copy;
}
}
