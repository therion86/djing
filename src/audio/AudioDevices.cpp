#include "AudioDevices.h"
#include "core/ControlCatalog.h"
#include "core/Text.h"

namespace dj
{
juce::var AudioDevices::Config::toVar() const
{
    auto* o = new juce::DynamicObject();
    o->setProperty ("type", type);
    o->setProperty ("device", device);
    o->setProperty ("sampleRate", sampleRate);
    o->setProperty ("bufferSize", bufferSize);
    o->setProperty ("master", routing.master);
    o->setProperty ("phones", routing.phones);
    o->setProperty ("booth", routing.booth);
    o->setProperty ("external", routing.external);
    juce::Array<juce::var> pairs;
    for (auto p : routing.decks) pairs.add (p);
    o->setProperty ("decks", pairs);
    return o;
}

AudioDevices::Config AudioDevices::Config::fromVar (const juce::var& v)
{
    const auto pair = [] (const juce::var& x, int fallback) { return x.isVoid() ? fallback : juce::jlimit (-1, 63, (int) x); };
    Config c;
    c.type = v["type"].toString();
    c.device = v["device"].toString();
    c.sampleRate = v["sampleRate"];
    c.bufferSize = v["bufferSize"];
    c.routing.master = pair (v["master"], 0);
    c.routing.phones = pair (v["phones"], -1);
    c.routing.booth = pair (v["booth"], -1);
    c.routing.external = v["external"];
    for (int d = 0; d < 4; ++d)
        c.routing.decks[(size_t) d] = pair (v["decks"][d], d);
    return c;
}

AudioDevices::AudioDevices (AudioEngine& e, ControlRegistry& r, SettingsManager& s) : engine (e), registry (r), settings (s)
{
    using Type = juce::AudioIODeviceType;
    using Mode = juce::WASAPIDeviceMode;
    for (auto* t : { Type::createAudioIODeviceType_WASAPI (Mode::shared), Type::createAudioIODeviceType_WASAPI (Mode::sharedLowLatency),
                     Type::createAudioIODeviceType_WASAPI (Mode::exclusive), Type::createAudioIODeviceType_ASIO() })
        if (t != nullptr)
        {
            t->scanForDevices();
            t->addListener (this);
            types.add (t);
        }
    startTimer (250);
}

AudioDevices::~AudioDevices()
{
    stopTimer();
    for (auto* t : types)
        t->removeListener (this);
    close();
}

juce::StringArray AudioDevices::getTypeNames() const
{
    juce::StringArray names;
    for (auto* t : types)
        names.add (t->getTypeName());
    return names;
}

juce::AudioIODeviceType* AudioDevices::findType (const juce::String& name) const
{
    for (auto* t : types)
        if (t->getTypeName() == name)
            return t;
    return nullptr;
}

juce::StringArray AudioDevices::getDeviceNames (const juce::String& type) const
{
    auto* t = findType (type);
    return t != nullptr ? t->getDeviceNames() : juce::StringArray();
}

void AudioDevices::rescan()
{
    for (auto* t : types)
        t->scanForDevices();
    sendChangeMessage();
}

void AudioDevices::openSaved()
{
    config.type = settings.get ("audio.type", "").toString();
    config.device = settings.get ("audio.device", "").toString();
    config.sampleRate = settings.get ("audio.sampleRate", 0.0);
    config.bufferSize = settings.get ("audio.bufferSize", 0);
    config.routing.master = settings.get ("audio.masterPair", 0);
    config.routing.phones = settings.get ("audio.phonesPair", -1);
    if (settings.contains ("audio.config"))
        config = Config::fromVar (settings.get ("audio.config", {}));

    if (config.device.isEmpty() && ! types.isEmpty())
    {
        // Erster Start: Standardgerät von Windows, ohne es dauerhaft festzuschreiben.
        auto* t = types.getFirst();
        config = {};
        config.type = t->getTypeName();
        const auto names = t->getDeviceNames();
        config.device = names[juce::jmax (0, t->getDefaultDeviceIndex (false))];
    }

    const auto error = config.device.isEmpty() ? T8 ("Es wurde kein Audiogerät gefunden.") : open();
    if (error.isNotEmpty() && onMessage)
        onMessage (error);
}

juce::String AudioDevices::apply (const Config& c)
{
    // Nur neu verteilt: Musik läuft dabei weiter.
    const bool sameDevice = running && device != nullptr && c.type == config.type && c.device == config.device && juce::exactlyEqual (c.sampleRate, config.sampleRate) && c.bufferSize == config.bufferSize;
    config = c;
    settings.set ("audio.config", c.toVar());
    if (! sameDevice)
        return open();
    engine.setRouting (config.routing);
    sendChangeMessage();
    return {};
}

juce::String AudioDevices::reopen() { return open(); }

juce::StringArray AudioDevices::getSetupNames() const
{
    juce::StringArray names;
    if (const auto setups = settings.get ("audio.setups", {}); auto* list = setups.getArray())
        for (auto& s : *list) names.add (s["name"].toString());
    names.sort (true);
    return names;
}

void AudioDevices::saveSetup (const juce::String& name)
{
    juce::Array<juce::var> list;
    if (const auto setups = settings.get ("audio.setups", {}); auto* old = setups.getArray())
        for (auto& s : *old)
            if (! s["name"].toString().equalsIgnoreCase (name)) list.add (s);
    auto setup = config.toVar();
    setup.getDynamicObject()->setProperty ("name", name);
    list.add (setup);
    settings.set ("audio.setups", list);
    settings.set ("audio.setup", name);
    sendChangeMessage();
}

juce::String AudioDevices::loadSetup (const juce::String& name)
{
    if (const auto setups = settings.get ("audio.setups", {}); auto* list = setups.getArray())
        for (auto& s : *list)
            if (s["name"].toString() == name)
            {
                settings.set ("audio.setup", name);
                return apply (Config::fromVar (s));
            }
    return "Setup nicht gefunden: " + name;
}

void AudioDevices::deleteSetup (const juce::String& name)
{
    juce::Array<juce::var> list;
    if (const auto setups = settings.get ("audio.setups", {}); auto* old = setups.getArray())
        for (auto& s : *old)
            if (s["name"].toString() != name) list.add (s);
    settings.set ("audio.setups", list);
    settings.set ("audio.setup", juce::String());
    sendChangeMessage();
}

void AudioDevices::close()
{
    if (device != nullptr)
    {
        device->stop();
        device->close();
        device.reset();
    }
    running = false;
}

juce::String AudioDevices::open()
{
    close();
    retryWhenPresent = false;
    engine.setRouting (config.routing);

    const auto fail = [this] (const juce::String& message)
    {
        close();
        sendChangeMessage();
        juce::Logger::writeToLog (message);
        return message;
    };

    auto* type = findType (config.type);
    if (type == nullptr || ! type->getDeviceNames().contains (config.device))
    {
        retryWhenPresent = true;
        return fail (T8 ("Audiogerät nicht angeschlossen: ") + config.device + T8 (" – wird automatisch verbunden, sobald es da ist."));
    }

    device.reset (type->createDevice (config.device, {}));
    if (device == nullptr)
        return fail (T8 ("Audiogerät lässt sich nicht öffnen: ") + config.device);

    // Gespeicherte Werte nur verwenden, wenn das Gerät sie anbietet.
    const auto rates = device->getAvailableSampleRates();
    double rate = config.sampleRate;
    if (! rates.contains (rate))
        rate = rates.contains (48000.0) ? 48000.0 : rates.contains (44100.0) ? 44100.0 : rates.isEmpty() ? 48000.0 : rates.getFirst();
    int buffer = config.bufferSize;
    if (! device->getAvailableBufferSizes().contains (buffer))
        buffer = device->getDefaultBufferSize();

    juce::BigInteger outputs;
    outputs.setRange (0, device->getOutputChannelNames().size(), true);
    if (const auto error = device->open ({}, outputs, rate, buffer); error.isNotEmpty())
        return fail (T8 ("Audiogerät lässt sich nicht öffnen: ") + config.device + " (" + error + ")");

    device->start (&engine);
    running = true;
    stalledTicks = -8;      // Anlaufzeit
    speedStartMs = 0.0;
    lastCallbacks = engine.getStats().callbacks;
    juce::Logger::writeToLog ("Audio: " + getStatusText());
    sendChangeMessage();
    return {};
}

void AudioDevices::markLost (const juce::String& reason)
{
    close();
    retryWhenPresent = true;
    juce::Logger::writeToLog (reason);
    if (onMessage)
        onMessage (reason);
    sendChangeMessage();
}

void AudioDevices::checkSpeed()
{
    // Manche Treiber (beobachtet: virtuelles Kabel im Exclusive-Modus) holen Audio im falschen Takt ab.
    const double now = juce::Time::getMillisecondCounterHiRes();
    const auto frames = engine.getStats().frames;
    if (speedStartMs <= 0.0)
    {
        speedStartMs = now;
        speedStartFrames = frames;
        return;
    }
    if (now - speedStartMs < 5000.0)
        return;

    const double speed = (double) (frames - speedStartFrames) / ((now - speedStartMs) * 0.001 * device->getCurrentSampleRate());
    speedStartMs = now;
    speedStartFrames = frames;
    if (std::abs (speed - 1.0) > 0.03 && onMessage)
        onMessage (T8 ("Der Treiber läuft mit falschem Tempo (") + juce::String (juce::roundToInt (speed * 100.0)) + T8 (" %). Bitte einen anderen Treiber wählen."));
}

void AudioDevices::timerCallback()
{
    if (running)
    {
        // Funktioniert bei jedem Treiber: Es zählt, ob wirklich noch Callbacks ankommen.
        const auto now = engine.getStats().callbacks;
        stalledTicks = now != lastCallbacks ? juce::jmin (stalledTicks + 1, 0) : stalledTicks + 1;
        lastCallbacks = now;
        if (stalledTicks >= 6)
            markLost (T8 ("Audiogerät getrennt: ") + config.device + T8 (". Die Decks wurden angehalten."));
        else if (stalledTicks == 0)
            checkSpeed();
    }

    if (! running)
    {
        // Ohne Gerät darf Play nicht "scharf" bleiben, sonst startet Musik unerwartet beim Wiederverbinden.
        for (int d = 0; d < AudioEngine::numDecks; ++d)
            if (auto& play = registry.get (deckId (d, "play")); play.isOn())
            {
                play.set (0.0);
                if (onMessage && ! retryWhenPresent)
                    onMessage (T8 ("Kein Audiogerät aktiv – bitte unter Einstellungen → Audio auswählen."));
            }
    }
}

void AudioDevices::audioDeviceListChanged()
{
    auto* type = findType (config.type);
    const bool present = type != nullptr && type->getDeviceNames().contains (config.device);

    if (running && ! present)
        markLost (T8 ("Audiogerät getrennt: ") + config.device + T8 (". Die Decks wurden angehalten."));
    else if (! running && present && retryWhenPresent)
    {
        const auto error = open();
        if (onMessage)
            onMessage (error.isEmpty() ? T8 ("Audiogerät wieder verbunden: ") + config.device : error);
    }
    sendChangeMessage();
}

double AudioDevices::getLatencyMs() const
{
    if (! running || device == nullptr || device->getCurrentSampleRate() <= 0.0)
        return 0.0;
    return 1000.0 * juce::jmax (device->getOutputLatencyInSamples(), device->getCurrentBufferSizeSamples()) / device->getCurrentSampleRate();
}

juce::String AudioDevices::getStatusText() const
{
    if (! running || device == nullptr)
        return T8 ("kein Gerät aktiv");
    return config.device + "  " + juce::String (device->getCurrentSampleRate() / 1000.0, 1) + " kHz  " + juce::String (getLatencyMs(), 1) + " ms";
}
}
