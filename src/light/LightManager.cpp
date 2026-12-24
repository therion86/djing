#include "LightManager.h"
#include "core/Text.h"
#include <algorithm>
#include <set>

namespace dj
{
using namespace light;

LightManager::LightManager (ControlRegistry& r, const juce::File& dataDir)
    : registry (r), file (dataDir.getChildFile ("licht.json")), typeFolder (dataDir.getChildFile ("lampen")), tempo (r), output (r)
{
    registry.markImplemented ("light.*");
    clock = [] { return juce::Time::getMillisecondCounterHiRes(); };
    std::copy (phaserTemplates().begin(), phaserTemplates().end(), phasers.begin());
    loadTypes();
    load();
    if (config.cid.isEmpty()) config.cid = juce::Uuid().toString();

    for (size_t p = 0; p < lightParameters.size(); ++p)
    {
        const auto id = lightParameterId ((int) p);
        shown[p] = registry.get (id).get();
        subscriptions.push_back (registry.subscribe (id, [this, p] (double v)
        {
            if (! juce::exactlyEqual (shown[p], v)) apply ((int) p, v);
        }));
    }
    const auto trigger = [this] (const char* id, std::function<void()> action)
    {
        auto& c = registry.get (id);
        // Über den Zähler, damit auch ein sehr kurzer Druck zählt.
        subscriptions.push_back (registry.subscribe (id, [&c, action, last = c.pressCount()] (double) mutable
        {
            if (const auto n = c.pressCount(); n != last) { last = n; action(); }
        }));
    };
    trigger ("light.next", [this] { step (1); });
    trigger ("light.prev", [this] { step (-1); });
    trigger ("light.all", [this]
    {
        std::vector<int> ids;
        for (auto& f : fixtures) ids.push_back (f.id);
        select (ids);
    });
    trigger ("light.reset", [this]
    {
        for (auto& f : fixtures)
            if (isSelected (f.id)) f.release();
        publish (false);
        reflect();
    });
    connectShow();
    connectLayouts();
    subscriptions.push_back (registry.subscribe ("light.highlight", [this] (double) { publish (false); }));
    publish (false);
}

LightManager::~LightManager()
{
    stopTimer();
    search.reset();
}

//==============================================================================
const Fixture* LightManager::find (int id) const
{
    for (auto& f : fixtures)
        if (f.id == id) return &f;
    return nullptr;
}

bool LightManager::isFree (int universe, int address, int footprint, const std::vector<int>& ignored) const
{
    for (auto& f : fixtures)
        if (f.universe == universe && std::find (ignored.begin(), ignored.end(), f.id) == ignored.end()
            && address <= f.lastAddress() && f.address <= address + footprint - 1) return false;
    return true;
}

/** Vergibt Adressen. Eine vorgegebene Adresse gilt wie eingegeben, auch wenn sie sich überschneidet: Doppelte Adressen sind manchmal gewollt. */
juce::Result LightManager::place (std::vector<Fixture*> list, int universe, int address)
{
    const bool automatic = universe <= 0 || address <= 0;
    std::vector<int> ignored;
    for (auto* f : list) ignored.push_back (f->id);
    int u = juce::jmax (1, universe), a = automatic ? 1 : address;
    for (auto* f : list)
    {
        const int size = f->mode != nullptr ? f->mode->footprint : 1;
        const auto next = [&] { if (a + size - 1 > 512) { ++u; a = 1; } };
        if (! automatic && f == list.front() && a + size - 1 > 512)
            return juce::Result::fail (T8 ("Die Lampe braucht ") + juce::String (size) + T8 (" Kanäle. Die letzte mögliche Startadresse ist ") + juce::String (513 - size) + ".");
        next();
        while (automatic && u <= maxUniverses && ! isFree (u, a, size, ignored)) { ++a; next(); }
        if (u > maxUniverses) return juce::Result::fail ("Kein Platz: Djing unterstützt " + juce::String (maxUniverses) + " Universen.");
        f->universe = u;
        f->address = a;
        a += size;
    }
    return juce::Result::ok();
}

juce::Result LightManager::add (const juce::String& typeKey, const juce::String& modeName, const juce::String& name, int count, int universe, int address)
{
    const auto type = findType (typeKey);
    const auto mode = type != nullptr ? type->findMode (modeName) : nullptr;
    if (mode == nullptr) return juce::Result::fail (T8 ("Bitte Lampe und Modus wählen."));
    count = juce::jlimit (1, 512, count);
    if (fixtures.size() + (size_t) count > 2048) return juce::Result::fail ("Mehr als 2048 Lampen sind nicht möglich.");
    std::vector<Fixture> added;
    for (int i = 0; i < count; ++i)
    {
        Fixture f;
        f.id = nextId + i;
        const auto base = name.trim().isEmpty() ? type->name : name.trim();
        f.name = count > 1 ? base + " " + juce::String (i + 1) : base;
        f.typeKey = typeKey;
        f.modeName = modeName;
        f.mode = mode;
        f.reset();
        added.push_back (std::move (f));
    }
    std::vector<Fixture*> list;
    for (auto& f : added) list.push_back (&f);
    if (const auto r = place (list, universe, address); r.failed()) return r;
    nextId += count;
    std::vector<int> ids;
    for (auto& f : added) { ids.push_back (f.id); fixtures.push_back (std::move (f)); }
    selection = ids;
    reflect();
    publish (true);
    return juce::Result::ok();
}

juce::Result LightManager::changeSelected (const juce::String& typeKey, const juce::String& modeName, const juce::String& name, int universe, int address)
{
    if (selection.empty()) return juce::Result::fail (T8 ("Bitte zuerst eine Lampe auswählen."));
    const auto type = findType (typeKey);
    const auto mode = type != nullptr ? type->findMode (modeName) : nullptr;
    if (mode == nullptr) return juce::Result::fail (T8 ("Bitte Lampe und Modus wählen."));
    auto changed = fixtures;
    std::vector<Fixture*> list;
    for (auto& f : changed)
        if (isSelected (f.id))
        {
            if (f.typeKey != typeKey || f.modeName != modeName)
            {
                f.typeKey = typeKey;
                f.modeName = modeName;
                f.mode = mode;
                f.reset();
            }
            if (name.trim().isNotEmpty())
                f.name = selection.size() > 1 ? name.trim() + " " + juce::String ((int) list.size() + 1) : name.trim();
            list.push_back (&f);
        }
    // Leere Adresse: Nur Typ oder Name ändern, solange die Lampe an ihrem Platz ins Universum passt.
    if (universe > 0 && address > 0)
    {
        if (const auto r = place (list, universe, address); r.failed()) return r;
    }
    else
        for (auto* f : list)
            if (f->lastAddress() > 512) return juce::Result::fail (f->name + T8 (" passt mit diesem Modus nicht mehr ins Universum. Bitte neue Adresse angeben."));
    fixtures = std::move (changed);
    reflect();
    publish (true);
    return juce::Result::ok();
}

void LightManager::removeSelected()
{
    std::erase_if (fixtures, [this] (auto& f) { return isSelected (f.id); });
    selection.clear();
    forgetRemovedFixtures();
    publish (true);
}

void LightManager::setInverted (bool pan, bool on)
{
    for (auto& f : fixtures)
        if (isSelected (f.id)) (pan ? f.invertPan : f.invertTilt) = on;
    publish (true);
}

juce::String LightManager::getProblem (const Fixture& f) const
{
    if (f.mode == nullptr) return "Lampentyp fehlt";
    for (auto& o : fixtures)
        if (o.id != f.id && o.universe == f.universe && f.address <= o.lastAddress() && o.address <= f.lastAddress())
            return T8 ("Überschneidung mit ") + o.name;
    return {};
}

//==============================================================================
void LightManager::select (std::vector<int> ids)
{
    std::erase_if (ids, [this] (int id) { return find (id) == nullptr; });
    if (ids == selection) return;
    selection = std::move (ids);
    reflect();
    publish (false);
}

void LightManager::step (int by)
{
    if (fixtures.empty()) return;
    int index = by > 0 ? -1 : (int) fixtures.size();
    for (int i = 0; i < (int) fixtures.size(); ++i)
        if (! selection.empty() && fixtures[(size_t) i].id == selection.front()) index = i;
    const int n = (int) fixtures.size();
    select ({ fixtures[(size_t) (((index + by) % n + n) % n)].id });
}

bool LightManager::selectionSupports (int parameter) const
{
    return std::any_of (fixtures.begin(), fixtures.end(), [&] (auto& f) { return isSelected (f.id) && supports (f, parameter); });
}

void LightManager::apply (int parameter, double value)
{
    shown[(size_t) parameter] = value;
    bool any = false;
    for (auto& f : fixtures)
        if (isSelected (f.id) && setParameter (f, parameter, value))
        {
            const auto channels = channelsFor (f, parameter);
            const auto touchOf = [&f] (int i) -> Touch& { return i < 0 ? f.dimmerTouched : f.touched[(size_t) i]; };
            for (const int i : channels)
            {
                auto& t = touchOf (i);
                if (t.state == Touch::hand && t.wave != nullptr && t.wave->relative && i >= 0) t.base = (double) f.values[(size_t) i];     // nur die Mitte der Bewegung verschieben
                else f.touch ({ i });
            }
            // Farbe und Position gehören zusammen: Ein Cue soll nicht nur den Rotanteil enthalten.
            for (const auto& linked : { std::pair { 2, 7 }, std::pair { 8, 9 } })
                if (parameter >= linked.first && parameter <= linked.second)
                    for (int p = linked.first; p <= linked.second; ++p)
                        for (const int i : channelsFor (f, p))
                            if (const auto& t = touchOf (i); std::find (channels.begin(), channels.end(), i) == channels.end()
                                                             && (t.state != Touch::hand || (t.wave != nullptr && ! t.wave->relative))) f.touch ({ i });
            any = true;
        }
    if (any) publish (false);
}

/** Ohne force bleiben Regler in Ruhe, an denen gerade jemand dreht. */
void LightManager::reflect (bool force)
{
    for (size_t p = 0; p < lightParameters.size(); ++p)
        for (const int id : selection)
            if (const auto* f = find (id))
                if (const auto v = f->isAnimated() ? getParameter (withBases (*f), (int) p) : getParameter (*f, (int) p))
                {
                    auto& c = registry.get (lightParameterId ((int) p));
                    if (! force && ! juce::exactlyEqual (c.get(), shown[p])) break;
                    c.set (*v);
                    shown[p] = c.get();
                    break;
                }
}

void LightManager::setChannel (int channel, juce::uint32 value)
{
    const auto* reference = first();
    if (reference == nullptr || reference->mode == nullptr || ! juce::isPositiveAndBelow (channel, (int) reference->values.size())) return;
    const auto mode = reference->mode;
    for (auto& f : fixtures)
        if (isSelected (f.id) && f.mode == mode)
        {
            f.values[(size_t) channel] = juce::jmin (value, mode->channels[(size_t) channel].maximum());
            f.touch ({ channel });
        }
    reflect();
    publish (false);
}

//==============================================================================
std::shared_ptr<const FixtureType> LightManager::findType (const juce::String& key) const
{
    for (auto& t : types)
        if (t->key == key) return t;
    return nullptr;
}

int LightManager::countUsing (const juce::String& key) const
{
    return (int) std::count_if (fixtures.begin(), fixtures.end(), [&] (auto& f) { return f.typeKey == key; });
}

void LightManager::loadTypes()
{
    types = builtInTypes();
    int broken = 0;
    for (const auto& f : typeFolder.findChildFiles (juce::File::findFiles, false, "*.gdtf;*.xml;*.xmlp;*.json"))
    {
        std::shared_ptr<const FixtureType> t;
        juce::String error;
        if (! f.hasFileExtension ("json")) t = readFixtureFile (f, error);
        else if (auto v = typeFromVar (juce::JSON::parse (f)))
        {
            auto copy = std::make_shared<FixtureType> (*v);
            copy->file = f;
            t = copy;
        }
        if (t == nullptr) { ++broken; juce::Logger::writeToLog ("Lampentyp nicht lesbar: " + f.getFullPathName() + " " + error); }
        else if (findType (t->key) == nullptr) types.push_back (t);
    }
    if (broken > 0) loadWarning = juce::String (broken) + T8 (" Lampentypen im Ordner \"lampen\" sind nicht lesbar.");
    std::stable_sort (types.begin(), types.end(), [] (auto& a, auto& b)
    {
        const bool x = a->key.startsWith ("builtin:"), y = b->key.startsWith ("builtin:");
        return x != y ? y : ! x && a->title().compareNatural (b->title()) < 0;
    });
}

void LightManager::bindModes()
{
    for (auto& f : fixtures)
    {
        const auto type = findType (f.typeKey);
        const auto mode = type != nullptr ? type->findMode (f.modeName) : nullptr;
        if (mode == f.mode) continue;
        const auto hand = takeHand (f, Category::all);
        f.mode = mode;
        f.reset();
        applyByHand (f, hand);
    }
}

juce::Result LightManager::importFixture (const juce::File& source, juce::String& key)
{
    juce::String error;
    const auto t = readFixtureFile (source, error);
    if (t == nullptr) return juce::Result::fail (error);
    if (typeFolder.createDirectory().failed()) return juce::Result::fail ("Der Ordner \"lampen\" ist nicht beschreibbar.");
    // Dieselbe Lampe ersetzt ihre alte Fassung, statt doppelt zu erscheinen.
    const auto old = findType (t->key);
    const bool replace = old != nullptr && old->file.hasFileExtension (source.getFileExtension());
    const auto target = replace ? old->file : typeFolder.getNonexistentChildFile (juce::File::createLegalFileName (t->title()).substring (0, 80), source.getFileExtension().toLowerCase(), false);
    if (source != target && ! source.copyFileTo (target)) return juce::Result::fail ("Die Datei konnte nicht kopiert werden.");
    target.setReadOnly (false);
    if (old != nullptr && ! replace) old->file.deleteFile();
    key = t->key;
    loadTypes();
    bindModes();
    publish (true);
    return juce::Result::ok();
}

juce::Result LightManager::saveCustom (juce::String& key, const juce::String& manufacturer, const juce::String& name, const juce::String& modeName, std::vector<Slot> slots)
{
    if (name.trim().isEmpty()) return juce::Result::fail ("Bitte einen Namen eingeben.");
    if (slots.empty() || slots.size() > 512) return juce::Result::fail (T8 ("Eine Lampe braucht 1 bis 512 Kanäle."));
    const auto old = findType (key);
    if (old != nullptr && ! old->isCustom()) return juce::Result::fail ("Nur eigene Lampen lassen sich bearbeiten.");
    const int size = (int) slots.size();
    for (auto& f : fixtures)
        if (old != nullptr && f.typeKey == key && f.address + size - 1 > 512)
            return juce::Result::fail (f.name + T8 (" passt mit so vielen Kanälen nicht mehr ins Universum."));
    FixtureType t;
    t.key = old != nullptr ? key : "eigen:" + juce::Uuid().toString();
    t.manufacturer = manufacturer.trim();
    t.name = name.trim();
    t.slots = std::move (slots);
    const auto mode = modeName.trim().isEmpty() ? juce::String (size) + T8 (" Kanäle") : modeName.trim();
    t.modes.push_back (std::make_shared<Mode> (modeFromSlots (mode, t.slots)));
    const auto target = old != nullptr ? old->file : typeFolder.getChildFile (t.key.fromFirstOccurrenceOf (":", false, false) + ".json");
    if (typeFolder.createDirectory().failed() || ! target.replaceWithText (juce::JSON::toString (typeToVar (t))))
        return juce::Result::fail ("Die Lampe konnte nicht gespeichert werden.");
    for (auto& f : fixtures)
        if (f.typeKey == t.key) f.modeName = mode;
    key = t.key;
    loadTypes();
    bindModes();
    reflect();
    publish (true);
    return juce::Result::ok();
}

juce::Result LightManager::removeType (const juce::String& key)
{
    const auto t = findType (key);
    if (t == nullptr || t->file == juce::File()) return juce::Result::fail (T8 ("Mitgelieferte Lampen lassen sich nicht löschen."));
    if (const int n = countUsing (key); n > 0) return juce::Result::fail (juce::String (n) + T8 (" Lampen im Patch benutzen diesen Typ."));
    if (! t->file.moveToTrash() && t->file.existsAsFile()) return juce::Result::fail (T8 ("Die Datei konnte nicht gelöscht werden."));
    loadTypes();
    publish (false);
    return juce::Result::ok();
}

//==============================================================================
juce::Result LightManager::setConfig (OutputConfig c)
{
    c.target = c.target.trim();
    if (c.target.isNotEmpty())
    {
        juce::StringArray parts;
        parts.addTokens (c.target, ".", {});
        bool ok = parts.size() == 4;
        for (auto& p : parts) ok = ok && p.isNotEmpty() && p.length() <= 3 && p.containsOnly ("0123456789") && p.getIntValue() <= 255;
        if (! ok) return juce::Result::fail (T8 ("Die Zieladresse muss eine IP-Adresse wie 192.168.0.10 sein."));
    }
    c.firstArtnet = juce::jlimit (0, 32767 - maxUniverses, c.firstArtnet);
    c.firstSacn = juce::jlimit (1, 63999 - maxUniverses, c.firstSacn);
    c.cid = config.cid;
    if (c == config) return juce::Result::ok();
    config = c;
    publish (true);
    return juce::Result::ok();
}

void LightManager::NodeSearch::run()
{
    juce::String e;
    auto result = findArtNodes (2500, [this] { return threadShouldExit(); }, e);
    if (threadShouldExit()) return;
    {
        const std::scoped_lock l (lock);
        nodes = std::move (result);
        error = e;
    }
    owner.sendChangeMessage();
}

void LightManager::searchNodes()
{
    if (isSearching()) return;
    search = std::make_unique<NodeSearch> (*this);
    search->startThread();
}

std::vector<ArtNode> LightManager::getNodes (juce::String& error) const
{
    if (search == nullptr) return {};
    const std::scoped_lock l (search->lock);
    error = search->error;
    return search->nodes;
}

//==============================================================================
void LightManager::publish (bool patchChanged)
{
    if (patchChanged) rebuildLayers();
    for (auto& f : fixtures) bindWaves (f, phasers);
    compose (fixtures, layers, moment());
    auto s = std::make_shared<LightScene>();
    s->fixtures = fixtures;
    s->layers = layers;
    s->tempo = &tempo;
    s->animated = std::any_of (fixtures.begin(), fixtures.end(), [] (auto& f) { return f.isAnimated(); });
    if (s->animated) startTimer (25);
    s->config = config;
    const bool highlight = registry.get ("light.highlight").isOn();
    for (auto& f : s->fixtures) f.highlight = highlight && isSelected (f.id);
    output.setScene (std::move (s));
    if (patchChanged) save();
    sendChangeMessage();
}

static bool readObject (const juce::File& f, juce::var& out)
{
    return f.existsAsFile() && juce::JSON::parse (f.loadFileAsString(), out).wasOk() && out.isObject();
}

void LightManager::load()
{
    const auto backup = file.getSiblingFile (file.getFileName() + ".bak");
    juce::var root;
    if (! readObject (file, root))
    {
        if (! file.existsAsFile() && ! backup.existsAsFile()) return;
        if (file.existsAsFile()) file.copyFileTo (file.getSiblingFile (file.getFileName() + ".defekt"));
        const bool ok = readObject (backup, root);
        loadWarning = ok ? T8 ("Die Lichteinstellungen waren beschädigt. Die letzte Sicherung wurde wiederhergestellt.") : T8 ("Die Lichteinstellungen waren beschädigt und sind leer.");
        if (! ok) return;
    }
    const auto c = root["verbindung"];
    config.sacn = c["protokoll"].toString() == "sacn";
    config.adapter = c["adapter"].toString();
    config.target = c["ziel"].toString();
    config.firstArtnet = juce::jlimit (0, 32767 - maxUniverses, (int) c.getProperty ("artnet", 0));
    config.firstSacn = juce::jlimit (1, 63999 - maxUniverses, (int) c.getProperty ("sacn", 1));
    config.cid = c["kennung"].toString();

    std::set<int> ids;
    if (const auto* list = root["lampen"].getArray())
        for (auto& v : *list)
        {
            Fixture f;
            f.id = (int) v["id"];
            if (f.id <= 0 || ! ids.insert (f.id).second) continue;
            f.name = v["name"].toString();
            f.typeKey = v["typ"].toString();
            f.modeName = v["modus"].toString();
            f.universe = juce::jlimit (1, maxUniverses, (int) v["universum"]);
            f.address = juce::jlimit (1, 512, (int) v["adresse"]);
            f.invertPan = v["panUmgekehrt"];
            f.invertTilt = v["tiltUmgekehrt"];
            nextId = juce::jmax (nextId, f.id + 1);
            fixtures.push_back (std::move (f));
        }
    bindModes();
    loadShow (root["show"]);
}

void LightManager::save()
{
    auto* root = new juce::DynamicObject();
    const juce::var value (root);
    auto* c = new juce::DynamicObject();
    root->setProperty ("verbindung", juce::var (c));
    c->setProperty ("protokoll", config.sacn ? "sacn" : "artnet");
    c->setProperty ("adapter", config.adapter);
    c->setProperty ("ziel", config.target);
    c->setProperty ("artnet", config.firstArtnet);
    c->setProperty ("sacn", config.firstSacn);
    c->setProperty ("kennung", config.cid);
    juce::Array<juce::var> list;
    for (auto& f : fixtures)
    {
        auto* o = new juce::DynamicObject();
        list.add (juce::var (o));
        o->setProperty ("id", f.id);
        o->setProperty ("name", f.name);
        o->setProperty ("typ", f.typeKey);
        o->setProperty ("modus", f.modeName);
        o->setProperty ("universum", f.universe);
        o->setProperty ("adresse", f.address);
        o->setProperty ("panUmgekehrt", f.invertPan);
        o->setProperty ("tiltUmgekehrt", f.invertTilt);
    }
    root->setProperty ("lampen", list);
    saveShow (*root);
    if (juce::var old; readObject (file, old)) file.copyFileTo (file.getSiblingFile (file.getFileName() + ".bak"));
    if (file.getParentDirectory().createDirectory().failed() || ! file.replaceWithText (juce::JSON::toString (value)))
        if (onMessage) onMessage (T8 ("Die Lichteinstellungen konnten nicht gespeichert werden: ") + file.getFullPathName());
}
}
