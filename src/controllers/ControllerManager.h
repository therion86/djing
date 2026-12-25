#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include <map>
#include "ControllerProfile.h"
#include "HidDevice.h"
#include "audio/TrackLoader.h"

namespace dj
{
/**
    Findet Controller, verbindet sie mit ihren Mappings und führt LEDs nach.
    Öffentliche Methoden: Message-Thread. Eingaben laufen direkt vom Geräte-Thread in die Registry,
    damit die Reaktionszeit nicht von der Oberfläche abhängt.
*/
class ControllerManager : public juce::ChangeBroadcaster, private juce::Timer, private JogTarget
{
public:
    ControllerManager (ControlRegistry&, AudioEngine&, TrackLoader&, const juce::File& folder);
    ~ControllerManager() override;

    /** Beginnt mit der Gerätesuche; danach werden An- und Abstecken laufend erkannt. */
    void start();

    struct DeviceInfo { juce::String key, status, note; bool usable = false, customised = false, hasProfile = false; };
    std::vector<DeviceInfo> getDevices() const;

    Bindings getBindings (const juce::String& device) const;
    void setBindings (const juce::String& device, Bindings);
    void restoreProfile (const juce::String& device);
    juce::Result exportMapping (const juce::String& device, const juce::File&) const;
    juce::Result importMapping (const juce::String& device, const juce::File&);
    juce::String describe (const juce::String& device, const juce::String& source) const;
    /** Alle Elemente eines HID-Profils; leer bei MIDI. */
    juce::StringArray getElements (const juce::String& device) const;
    juce::String getLastSignal (const juce::String& device) const;

    /** Wartet auf die nächste Bewegung an einem Controller und ordnet sie zu. Leer = abbrechen. */
    void learn (const juce::String& target);
    juce::String getLearnTarget() const { return learnTarget; }

    std::function<void (const juce::String&)> onMessage;

    /** Für Tests: ein Gerät ohne Hardware. Ausgaben landen bei sent. */
    void addVirtualDevice (const juce::String& name, std::function<void (const juce::MidiMessage&)> sent);
    void injectMidi (const juce::String& device, const juce::MidiMessage&);
    void addVirtualHid (const ControllerProfile&, std::function<void (const HidDevice::Report&)> sent);
    void injectHid (const juce::String& device, const HidDevice::Report&);
    void tick() { timerCallback(); }

private:
    struct Device;
    void timerCallback() override;
    void scan();
    void connect (std::unique_ptr<Device>);
    void disconnect (const juce::String& key);
    void process (Device&, const InputEvent&, bool adopt);
    void updateFeedback (Device&);
    void updateHidOutput (Device&, bool shift);
    void updateRings (Device&);
    double feedbackValue (const juce::String& target) const;
    void setLearnMode (bool);
    void finishLearning();
    Device* find (const juce::String& key) const;
    juce::File mappingFile (const juce::String& key) const;
    void loadMapping (Device&);
    void saveMapping (Device&);
    void loadProfiles();
    void say (const juce::String& m) const { if (onMessage) onMessage (m); }
    void jogMoved (int deck, double steps) override;
    void jogTouched (int deck, bool) override;
    void updateJogs();

    ControlRegistry& registry;
    AudioEngine& engine;
    TrackLoader& loader;
    const juce::File folder;
    std::vector<ControllerProfile> profiles;
    std::vector<std::unique_ptr<Device>> devices;
    std::vector<DeviceInfo> others;             // erkannt, aber ohne Profil oder belegt
    std::map<juce::String, int> retryTicks;
    int ticks = 0;
    bool scanning = false;

    juce::String learnTarget;                   // Message-Thread
    juce::CriticalSection learnLock;
    bool learnActive = false, learnShift = false;
    LearnDetector detector;
    Device* learnDevice = nullptr;

    struct Jog { bool touched = false, scratching = false; double target = 0.0, pulse = 0.0, lastMs = 0.0; };
    juce::CriticalSection jogLock;
    std::array<Jog, (size_t) AudioEngine::numDecks> jogs;
    std::array<float, (size_t) AudioEngine::numDecks> meters {};

    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    ControlRegistry::Subscription learnSubscription;
    std::vector<ControlRegistry::Subscription> subscriptions;
};
}
