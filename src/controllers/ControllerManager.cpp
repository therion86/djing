#include "ControllerManager.h"
#include "core/ControlCatalog.h"
#include "core/Text.h"

namespace dj
{
struct ControllerManager::Device : juce::MidiInputCallback
{
    Device (ControllerManager& m, juce::String k) : manager (m), key (std::move (k)), mapping (m.registry, m) {}
    ~Device() override
    {
        // Zuerst die Eingänge beenden, danach gehaltene Tasten lösen.
        if (midiIn != nullptr) midiIn->stop();
        midiIn.reset();
        if (hid != nullptr)
        {
            HidDevice::Report off ((size_t) juce::jmax (1, hid->outputLength()), 0);
            off[0] = (std::uint8_t) profile.outputReport;
            hid->write (off);
            hid.reset();
        }
        mapping.releaseAll();
    }

    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m) override
    {
        midiDecoder.decode (m.getRawData(), m.getRawDataSize(), [this] (const InputEvent& e) { manager.process (*this, e, false); });
    }

    void send (const juce::MidiMessage& m)
    {
        if (midiOut != nullptr) midiOut->sendMessageNow (m);
        if (sent) sent (m);
    }

    ControllerManager& manager;
    const juce::String key;
    ControllerProfile profile;
    bool hasProfile = false, customised = false;
    juce::String identifier, note;              // MIDI-Kennung bzw. HID-Pfad

    juce::CriticalSection lock;                 // schützt mapping, values, lastSignal, lastInput
    MappingEngine mapping;
    std::map<juce::String, double> values, lastInput;
    InputEvent lastSignal;

    MidiDecoder midiDecoder;
    std::unique_ptr<HidDecoder> hidDecoder;
    std::map<juce::String, double> learnBase;
    std::map<juce::String, int> leds;           // zuletzt gesendet
    HidDevice::Report lastReport;
    std::function<void (const juce::MidiMessage&)> sent;
    std::unique_ptr<juce::MidiOutput> midiOut;
    std::unique_ptr<HidDevice> hid;
    std::unique_ptr<juce::MidiInput> midiIn;
};

ControllerManager::ControllerManager (ControlRegistry& r, AudioEngine& e, TrackLoader& l, const juce::File& f) : registry (r), engine (e), loader (l), folder (f)
{
    registry.markImplemented ("controller.*");
    for (int d = 0; d < AudioEngine::numDecks; ++d)
        registry.markImplemented (deckId (d, "jog*"));
    loadProfiles();
    learnSubscription = registry.subscribe ("controller.learn", [this] (double v) { setLearnMode (v >= 0.5); });
    startTimerHz (30);
}

ControllerManager::~ControllerManager()
{
    alive.reset();
    stopTimer();
    registry.setLearnMode (nullptr);
    devices.clear();
}

void ControllerManager::loadProfiles()
{
    // Eigene Profile zuerst: Sie dürfen mitgelieferte ersetzen.
    for (auto& f : folder.getChildFile ("profiles").findChildFiles (juce::File::findFiles, false, "*.json"))
    {
        ControllerProfile p;
        juce::String error;
        if (ControllerProfile::parse (f.loadFileAsString(), p, error)) profiles.push_back (std::move (p));
        else juce::Logger::writeToLog ("Controller-Profil " + f.getFileName() + ": " + error);
    }
    for (auto& p : ControllerProfile::builtIn())
        profiles.push_back (std::move (p));
}

void ControllerManager::start()
{
    scanning = true;
    scan();
}

ControllerManager::Device* ControllerManager::find (const juce::String& key) const
{
    for (auto& d : devices) if (d->key == key) return d.get();
    return nullptr;
}

//==============================================================================
void ControllerManager::scan()
{
    std::vector<DeviceInfo> found;
    juce::StringArray present;
    const auto shouldTry = [this] (const juce::String& id) { auto& t = retryTicks[id]; if (ticks < t) return false; t = ticks + 300; return true; };
    const auto uniqueKey = [this] (const juce::String& name)
    {
        auto key = name;
        for (int n = 2; find (key) != nullptr; ++n) key = name + " #" + juce::String (n);
        return key;
    };
    const auto isConnected = [this] (const juce::String& id) { return std::any_of (devices.begin(), devices.end(), [&id] (auto& d) { return d->identifier == id; }); };

    juce::StringArray covered;                  // MIDI-Anschlüsse, die zu einem per HID gesteuerten Gerät gehören
    for (auto& info : HidInfo::all())
    {
        const auto it = std::find_if (profiles.begin(), profiles.end(), [&info] (auto& p) { return p.isHid() && p.vendor == info.vendor && p.product == info.product; });
        if (it == profiles.end())
        {
            if (const auto vendor = djVendorName (info.vendor); vendor.isNotEmpty())
                found.push_back ({ vendor + " (HID " + juce::String::toHexString (info.product) + ")", T8 ("erkannt, aber kein HID-Profil vorhanden"), T8 ("Falls das Gerät auch als MIDI-Gerät erscheint, lässt es sich darüber anlernen.") });
            continue;
        }
        present.add (info.path);
        covered.add (it->name);
        if (isConnected (info.path))
            continue;
        if (! shouldTry (info.path))
        {
            found.push_back ({ it->name, "belegt oder nicht lesbar", {} });
            continue;
        }
        auto device = std::make_unique<Device> (*this, uniqueKey (it->name));
        device->identifier = info.path;
        device->profile = *it;
        device->hasProfile = true;
        device->note = it->note;
        device->hid = HidDevice::open (info.path);
        if (device->hid == nullptr)
        {
            found.push_back ({ it->name, "belegt oder nicht lesbar", {} });
            continue;
        }
        for (auto& in : device->profile.inputs)
            if (HidDevice::Report r; in.calibrationReport != 0 && device->hid->readFeature (in.calibrationReport, r) && in.calibrationOffset + 3 < (int) r.size())
            {
                const auto at = (size_t) in.calibrationOffset;
                const int low = r[at] | r[at + 1] << 8, high = r[at + 2] | r[at + 3] << 8;
                if (high <= 4095 && high - low > 2000) { in.min = low; in.max = high; }
            }
        device->hidDecoder = std::make_unique<HidDecoder> (device->profile);
        connect (std::move (device));
    }

    const auto outputs = juce::MidiOutput::getAvailableDevices();
    for (auto& info : juce::MidiInput::getAvailableDevices())
    {
        present.add (info.identifier);
        if (isConnected (info.identifier) || std::any_of (covered.begin(), covered.end(), [&info] (auto& c) { return info.name.contains (c); }))
            continue;
        if (! shouldTry (info.identifier))
        {
            found.push_back ({ info.name, T8 ("von einem anderen Programm belegt"), {} });
            continue;
        }
        auto device = std::make_unique<Device> (*this, uniqueKey (info.name));
        device->identifier = info.identifier;
        device->midiIn = juce::MidiInput::openDevice (info.identifier, device.get());
        if (device->midiIn == nullptr)
        {
            found.push_back ({ info.name, T8 ("von einem anderen Programm belegt"), {} });
            continue;
        }
        for (auto& out : outputs)
            if (out.name == info.name && device->midiOut == nullptr)
                device->midiOut = juce::MidiOutput::openDevice (out.identifier);
        for (auto& p : profiles)
            if (! p.isHid() && info.name.containsIgnoreCase (p.midiName))
            {
                device->profile = p;
                device->hasProfile = true;
                device->note = p.note;
                break;
            }
        connect (std::move (device));
    }

    juce::StringArray gone;
    for (auto& d : devices)
        if (d->identifier.isNotEmpty() && ! present.contains (d->identifier))
            gone.add (d->key);
    for (auto& key : gone)
        disconnect (key);
    // Nach dem Abstecken sofort wieder verbinden dürfen
    std::erase_if (retryTicks, [&present] (auto& r) { return ! present.contains (r.first); });

    const auto same = [] (auto& a, auto& b) { return a.key == b.key && a.status == b.status; };
    if (! std::equal (found.begin(), found.end(), others.begin(), others.end(), same))
    {
        others = std::move (found);
        sendChangeMessage();
    }
}

void ControllerManager::connect (std::unique_ptr<Device> device)
{
    auto& d = *devices.emplace_back (std::move (device));
    loadMapping (d);

    if (d.hid != nullptr)
    {
        // Reglerstellungen nur übernehmen, wenn nichts läuft; sonst gilt Soft Takeover, damit nichts springt.
        bool playing = false;
        for (int i = 0; i < AudioEngine::numDecks; ++i)
            playing = playing || registry.get (deckId (i, "play")).isOn();
        if (HidDevice::Report r; d.hid->readInput (d.profile.inputReport, r))
            d.hidDecoder->decode (r, [this, &d, playing] (const InputEvent& e) { if (! e.button) process (d, e, ! playing); });

        const auto weak = std::weak_ptr<bool> (alive);
        d.hid->start ([this, &d] (const HidDevice::Report& r) { d.hidDecoder->decode (r, [this, &d] (const InputEvent& e) { process (d, e, false); }); },
                      [this, weak, id = d.identifier]
                      {
                          juce::MessageManager::callAsync ([this, weak, id]
                          {
                              if (weak.lock() == nullptr) return;
                              for (auto& x : devices)
                                  if (x->identifier == id) { disconnect (juce::String (x->key)); break; }
                          });
                      });
    }
    if (d.midiIn != nullptr)
        d.midiIn->start();
    if (d.hasProfile || d.customised)
        say ("Controller verbunden: " + d.key);
    juce::Logger::writeToLog ("Controller verbunden: " + d.key + (d.hid != nullptr ? " (HID)" : " (MIDI)") + ", Zuordnungen: " + juce::String (d.mapping.getBindings().size()));
    sendChangeMessage();
}

void ControllerManager::disconnect (const juce::String& key)
{
    const auto it = std::find_if (devices.begin(), devices.end(), [&key] (auto& d) { return d->key == key; });
    if (it == devices.end())
        return;
    {
        const juce::ScopedLock sl (learnLock);
        if (learnDevice == it->get()) { learnDevice = nullptr; detector.reset(); }
    }
    const bool notable = (*it)->hasProfile || (*it)->customised;
    retryTicks.erase ((*it)->identifier);
    auto device = std::move (*it);
    devices.erase (it);
    device.reset();
    juce::Logger::writeToLog ("Controller getrennt: " + key);
    if (notable)
        say ("Controller getrennt: " + key);
    sendChangeMessage();
}

std::vector<ControllerManager::DeviceInfo> ControllerManager::getDevices() const
{
    std::vector<DeviceInfo> list;
    for (auto& d : devices)
    {
        const auto count = d->mapping.getBindings().size();
        list.push_back ({ d->key, juce::String (d->hid != nullptr ? "HID" : "MIDI") + " verbunden, " + (d->customised ? "eigene Belegung" : d->hasProfile ? "Profil-Belegung" : "noch ohne Belegung")
                                      + (count > 0 ? ", " + juce::String (count) + " Zuordnungen" : juce::String()),
                          d->note, true, d->customised, d->hasProfile });
    }
    // Geräte mit Belegung zuerst
    std::stable_sort (list.begin(), list.end(), [] (auto& a, auto& b) { return (a.hasProfile || a.customised) > (b.hasProfile || b.customised); });
    list.insert (list.end(), others.begin(), others.end());
    return list;
}

//==============================================================================
void ControllerManager::process (Device& d, const InputEvent& e, bool adopt)
{
    const double now = juce::Time::getMillisecondCounterHiRes();
    {
        const juce::ScopedLock sl (learnLock);
        const juce::ScopedLock dl (d.lock);
        d.lastSignal = e;
        d.lastInput[e.source] = now;
        const bool known = d.values.contains (e.source);
        const double before = known ? d.values[e.source] : e.value;
        d.values[e.source] = e.value;
        if (learnActive && ! adopt)
        {
            // Die Shift-Taste bleibt beim Anlernen Shift.
            const auto& all = d.mapping.getBindings();
            const bool isShiftKey = std::any_of (all.begin(), all.end(), [&e] (auto& b) { return b.source == e.source && b.target == "controller.shift"; });
            if (! isShiftKey)
            {
                if (learnDevice != nullptr && learnDevice != &d)
                    return;
                if (d.hid != nullptr && ! e.button)
                {
                    // Zittern anderer Regler darf nicht gelernt werden.
                    const double base = d.learnBase.try_emplace (e.source, before).first->second;
                    if (std::abs (e.value - base) < 0.05)
                        return;
                }
                if (! e.button || e.value > 0.0 || learnDevice != nullptr)
                {
                    learnDevice = &d;
                    learnShift = learnShift || d.mapping.isShift();
                    detector.feed (e, now);
                }
                return;
            }
        }
        d.mapping.handle (e, adopt);
    }
}

void ControllerManager::setLearnMode (bool on)
{
    if (on)
    {
        auto mode = std::make_shared<LearnMode>();
        mode->select = [this] (Control& c) { learn (c.spec.id); };
        mode->state = [this] (const Control& c)
        {
            if (c.spec.id == learnTarget) return 2;
            for (auto& d : devices)
                for (auto& b : d->mapping.getBindings())
                    if (b.target == c.spec.id) return 1;
            return 0;
        };
        registry.setLearnMode (std::move (mode));
        say (T8 ("MIDI Learn: Bedienelement anklicken, dann am Controller bewegen. Esc beendet."));
    }
    else
    {
        registry.setLearnMode (nullptr);
        learn ({});
    }
    sendChangeMessage();
}

void ControllerManager::learn (const juce::String& target)
{
    learnTarget = target;
    {
        const juce::ScopedLock sl (learnLock);
        detector.reset();
        learnDevice = nullptr;
        learnShift = false;
        learnActive = target.isNotEmpty();
        for (auto& d : devices) d->learnBase.clear();
    }
    if (target.isNotEmpty())
        say (registry.get (target).spec.name + T8 (": jetzt am Controller bewegen oder drücken"));
    sendChangeMessage();
}

void ControllerManager::finishLearning()
{
    Binding b;
    Device* device = nullptr;
    {
        const juce::ScopedLock sl (learnLock);
        if (! learnActive || learnDevice == nullptr || ! detector.finished (juce::Time::getMillisecondCounterHiRes()))
            return;
        b = detector.result;
        b.shift = learnShift;
        device = learnDevice;
        learnActive = false;
        learnDevice = nullptr;
        detector.reset();
    }
    b.target = std::exchange (learnTarget, {});
    const auto& spec = registry.get (b.target).spec;
    if (b.target.endsWith (".jog") && b.mode != BindingMode::relative)
    {
        say (T8 ("Für das Jogwheel wird ein Drehgeber benötigt; dieses Element sendet keine relativen Werte."));
        return sendChangeMessage();
    }

    auto bindings = device->mapping.getBindings();
    juce::String replaced;
    std::erase_if (bindings, [&] (auto& x)
    {
        if (x.source != b.source || x.shift != b.shift) return false;
        if (x.target != b.target) replaced = registry.get (x.target).spec.name;
        return true;
    });
    bindings.push_back (b);
    setBindings (device->key, std::move (bindings));
    say (spec.name + T8 (" → ") + (b.shift ? "Shift + " : "") + describe (device->key, b.source) + (replaced.isNotEmpty() ? " (vorher: " + replaced + ")" : juce::String()));
}

//==============================================================================
Bindings ControllerManager::getBindings (const juce::String& key) const
{
    auto* d = find (key);
    return d != nullptr ? d->mapping.getBindings() : Bindings();
}

void ControllerManager::setBindings (const juce::String& key, Bindings b)
{
    auto* d = find (key);
    if (d == nullptr)
        return;
    {
        const juce::ScopedLock sl (d->lock);
        d->mapping.setBindings (std::move (b));
    }
    d->customised = true;
    d->leds.clear();
    saveMapping (*d);
    sendChangeMessage();
}

juce::File ControllerManager::mappingFile (const juce::String& key) const { return folder.getChildFile (juce::File::createLegalFileName (key) + ".json"); }

void ControllerManager::loadMapping (Device& d)
{
    auto source = d.profile.bindings;
    if (const auto f = mappingFile (d.key); f.existsAsFile())
    {
        juce::var v;
        if (juce::JSON::parse (f.loadFileAsString(), v).wasOk() && v["bindings"].isArray())
        {
            source = v["bindings"];
            d.customised = true;
        }
        else
        {
            f.copyFileTo (f.withFileExtension (".defekt"));
            say (T8 ("Belegung ist beschädigt, Vorgabe wird verwendet: ") + d.key);
        }
    }
    const juce::ScopedLock sl (d.lock);
    d.mapping.setBindings (bindingsFromVar (source, registry));
}

static juce::Result writeMapping (const juce::File& f, const juce::String& key, const Bindings& b)
{
    auto* o = new juce::DynamicObject();
    const juce::var root (o);
    o->setProperty ("device", key);
    o->setProperty ("bindings", bindingsToVar (b));
    f.getParentDirectory().createDirectory();
    return f.replaceWithText (juce::JSON::toString (root)) ? juce::Result::ok() : juce::Result::fail ("Datei nicht beschreibbar: " + f.getFullPathName());
}

void ControllerManager::saveMapping (Device& d)
{
    if (const auto r = writeMapping (mappingFile (d.key), d.key, d.mapping.getBindings()); r.failed())
        say (r.getErrorMessage());
}

void ControllerManager::restoreProfile (const juce::String& key)
{
    auto* d = find (key);
    if (d == nullptr)
        return;
    const auto f = mappingFile (key);
    if (f.existsAsFile())
        f.moveFileTo (f.withFileExtension (".alt"));        // Rückweg offen halten
    d->customised = false;
    d->leds.clear();
    loadMapping (*d);
    sendChangeMessage();
}

juce::Result ControllerManager::exportMapping (const juce::String& key, const juce::File& f) const { return writeMapping (f, key, getBindings (key)); }

juce::Result ControllerManager::importMapping (const juce::String& key, const juce::File& f)
{
    juce::var v;
    if (const auto r = juce::JSON::parse (f.loadFileAsString(), v); r.failed() || ! v["bindings"].isArray())
        return juce::Result::fail ("Keine gültige Belegungsdatei: " + f.getFileName());
    int skipped = 0;
    auto b = bindingsFromVar (v["bindings"], registry, &skipped);
    const auto count = b.size();
    if (count == 0)
        return juce::Result::fail ("Die Datei enthält keine verwendbaren Zuordnungen.");
    setBindings (key, std::move (b));
    say (juce::String (count) + " Zuordnungen importiert" + (skipped > 0 ? ", " + juce::String (skipped) + T8 (" unbekannte übersprungen") : juce::String()));
    return juce::Result::ok();
}

juce::String ControllerManager::describe (const juce::String& key, const juce::String& source) const
{
    if (auto* d = find (key))
        if (auto* in = d->profile.find (source))
            return in->name;
    return describeSource (source);
}

juce::StringArray ControllerManager::getElements (const juce::String& key) const
{
    juce::StringArray list;
    if (auto* d = find (key))
        for (auto& i : d->profile.inputs) list.add (i.id);
    return list;
}

juce::String ControllerManager::getLastSignal (const juce::String& key) const
{
    auto* d = find (key);
    if (d == nullptr)
        return {};
    InputEvent e;
    { const juce::ScopedLock sl (d->lock); e = d->lastSignal; }
    if (e.source.isEmpty())
        return {};
    return describe (key, e.source) + ": " + (e.button ? (e.value > 0.0 ? T8 ("gedrückt") : "losgelassen") : juce::String (e.value * 100.0, 1) + " %");
}

//==============================================================================
void ControllerManager::timerCallback()
{
    ++ticks;
    finishLearning();
    updateJogs();
    for (int c = 0; c < AudioEngine::numDecks; ++c)
        meters[(size_t) c] = juce::jmax (engine.getMixer().channels[(size_t) c]->controllerMeter.take(), meters[(size_t) c] * 0.85f);
    for (auto& d : devices)
        updateFeedback (*d);
    if (scanning && ticks % 60 == 0)
        scan();
}

double ControllerManager::feedbackValue (const juce::String& target) const
{
    if (target.contains (".hotcue."))
    {
        const auto track = loader.getTrack (target.substring (5, 6).getIntValue() - 1 < AudioEngine::numDecks ? target.substring (5, 6).getIntValue() - 1 : 0);
        const int i = target.getTrailingIntValue() - 1;
        return track != nullptr && juce::isPositiveAndBelow (i, 8) && track->meta.hotCues[(size_t) i].load() >= 0.0 ? 1.0 : 0.0;
    }
    const auto& c = registry.get (target);
    return (c.get() - c.spec.min) / (c.spec.max - c.spec.min);
}

void ControllerManager::updateFeedback (Device& d)
{
    const auto& bindings = d.mapping.getBindings();         // wird nur auf diesem Thread geändert
    const bool shift = d.mapping.isShift();

    if (d.hid != nullptr && ! d.profile.outputs.empty())
    {
        HidDevice::Report r ((size_t) d.hid->outputLength(), 0);
        r[0] = (std::uint8_t) d.profile.outputReport;
        for (auto& o : d.profile.outputs)
        {
            if (o.offset >= (int) r.size())
                continue;
            int value = 0;
            if (o.meter >= 0)
            {
                const float peak = o.meter < AudioEngine::numDecks ? meters[(size_t) o.meter] : 0.0f;
                value = juce::Decibels::gainToDecibels (peak, -100.0f) >= (float) o.threshold ? o.on : o.off;
            }
            else
            {
                for (auto& b : bindings)
                    if (b.source == o.element && b.shift == o.shift && b.feedback)
                        value = feedbackValue (b.target) >= 0.5 ? o.on : o.off;
            }
            r[(size_t) o.offset] = (std::uint8_t) value;
        }
        if (r != d.lastReport)
        {
            d.hid->write (r);
            d.lastReport = std::move (r);
        }
        return;
    }
    if (d.midiOut == nullptr && ! d.sent)
        return;

    const double now = juce::Time::getMillisecondCounterHiRes();
    for (auto& b : bindings)
    {
        const bool motor = b.mode == BindingMode::absolute && b.motor;
        if (! b.feedback || (b.mode != BindingMode::button && ! motor))
            continue;
        const bool layered = std::any_of (bindings.begin(), bindings.end(), [&b] (auto& x) { return x.shift && x.source == b.source; });
        if (b.shift != (layered && shift))
            continue;
        double value = feedbackValue (b.target);
        if (motor)
        {
            // Nicht gegen die Hand arbeiten
            const juce::ScopedLock sl (d.lock);
            if (const auto it = d.lastInput.find (b.source); it != d.lastInput.end() && now - it->second < 400.0)
                continue;
            if (b.invert) value = 1.0 - value;
        }
        const auto p = juce::StringArray::fromTokens (b.source, ":", {});
        const int channel = p[1].getIntValue(), number = p[2].getIntValue();
        const bool fine = p[0] == "cc14" || p[0] == "pitch";
        const int out = motor ? juce::roundToInt (value * (fine ? 16383 : 127)) : (value >= 0.5 ? b.ledOn : b.ledOff);
        if (const auto [it, isNew] = d.leds.try_emplace (b.source, out); ! isNew)
        {
            if (it->second == out) continue;
            it->second = out;
        }
        if (channel < 1 || channel > 16)
            continue;
        if (p[0] == "note")       d.send (juce::MidiMessage (0x90 | (channel - 1), number, out));
        else if (p[0] == "cc")    d.send (juce::MidiMessage::controllerEvent (channel, number, out));
        else if (p[0] == "pitch") d.send (juce::MidiMessage::pitchWheel (channel, out));
        else if (p[0] == "cc14")
        {
            d.send (juce::MidiMessage::controllerEvent (channel, number, out >> 7));
            d.send (juce::MidiMessage::controllerEvent (channel, number + 32, out & 127));
        }
    }
}

//==============================================================================
static constexpr double secondsPerStep = 1.8 / 256.0;       // eine Umdrehung bei 33 1/3 U/min auf 256 Schritte

void ControllerManager::jogTouched (int deck, bool down)
{
    if (! juce::isPositiveAndBelow (deck, AudioEngine::numDecks))
        return;
    const juce::ScopedLock sl (jogLock);
    auto& j = jogs[(size_t) deck];
    j.touched = down;
    if (down && ! j.scratching)
    {
        j.target = engine.deck (deck).getPosition().frame;
        engine.deck (deck).beginScratch (j.target);
        j.scratching = true;
    }
    else if (! down && std::exchange (j.scratching, false))
    {
        engine.deck (deck).endScratch();
    }
}

void ControllerManager::jogMoved (int deck, double steps)
{
    if (! juce::isPositiveAndBelow (deck, AudioEngine::numDecks))
        return;
    const juce::ScopedLock sl (jogLock);
    auto& j = jogs[(size_t) deck];
    auto& d = engine.deck (deck);
    j.lastMs = juce::Time::getMillisecondCounterHiRes();
    if (! j.scratching)
    {
        if (registry.get (deckId (deck, "play")).isOn())
        {
            j.pulse += steps;           // läuft und nicht berührt: anschieben oder bremsen
            return;
        }
        j.target = d.getPosition().frame;
        d.beginScratch (j.target);
        j.scratching = true;
    }
    j.target = juce::jmax (0.0, j.target + steps * secondsPerStep * d.getPosition().trackRate);
    d.scratchTo (j.target);
}

void ControllerManager::updateJogs()
{
    const juce::ScopedLock sl (jogLock);
    for (int i = 0; i < AudioEngine::numDecks; ++i)
    {
        auto& j = jogs[(size_t) i];
        engine.deck (i).setJogBend (juce::jlimit (-0.3, 0.3, std::exchange (j.pulse, 0.0) * secondsPerStep * 30.0 * 0.3));
        if (j.scratching && ! j.touched && juce::Time::getMillisecondCounterHiRes() - j.lastMs > 120.0)
        {
            j.scratching = false;
            engine.deck (i).endScratch();
        }
    }
}

//==============================================================================
void ControllerManager::addVirtualDevice (const juce::String& name, std::function<void (const juce::MidiMessage&)> sent)
{
    auto d = std::make_unique<Device> (*this, name);
    d->sent = std::move (sent);
    connect (std::move (d));
}

void ControllerManager::injectMidi (const juce::String& device, const juce::MidiMessage& m)
{
    if (auto* d = find (device)) d->handleIncomingMidiMessage (nullptr, m);
}
}
