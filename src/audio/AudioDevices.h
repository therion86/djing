#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include "AudioEngine.h"
#include "settings/SettingsManager.h"

namespace dj
{
/**
    AudioDeviceManager des Projekts: Treiber, Gerät, Format und Ausgangspaare.
    Wechselt nie von selbst auf ein anderes Gerät. Fehlt das gewählte, wartet es darauf.
*/
class AudioDevices : public juce::ChangeBroadcaster, private juce::Timer, private juce::AudioIODeviceType::Listener
{
public:
    struct Config
    {
        juce::String type, device;
        double sampleRate = 0.0;    // 0 = Vorgabe des Geräts
        int bufferSize = 0;
        AudioEngine::Routing routing;

        juce::var toVar() const;
        static Config fromVar (const juce::var&);
    };

    AudioDevices (AudioEngine&, ControlRegistry&, SettingsManager&);
    ~AudioDevices() override;

    void openSaved();                               // beim Start
    juce::String apply (const Config&);             // öffnet und speichert; liefert Fehlertext oder leer
    juce::String reopen();                          // Verbindung zum gewählten Gerät neu aufbauen
    void rescan();

    /** Benannte Audio-Setups, z. B. "Zuhause" und "Club". */
    juce::StringArray getSetupNames() const;
    juce::String getSetupName() const               { return settings.get ("audio.setup", {}).toString(); }
    void saveSetup (const juce::String& name);
    juce::String loadSetup (const juce::String& name);
    void deleteSetup (const juce::String& name);

    const Config& getConfig() const noexcept        { return config; }
    juce::StringArray getTypeNames() const;
    juce::StringArray getDeviceNames (const juce::String& type) const;
    juce::AudioIODevice* getDevice() const noexcept { return device.get(); }
    bool isRunning() const noexcept                 { return running; }
    double getLatencyMs() const;
    juce::String getStatusText() const;

    static juce::String pairName (int pair)         { return juce::String (pair * 2 + 1) + "/" + juce::String (pair * 2 + 2); }

    std::function<void (const juce::String&)> onMessage;

private:
    juce::AudioIODeviceType* findType (const juce::String&) const;
    juce::String open();
    void close();
    void checkSpeed();
    void markLost (const juce::String& reason);
    void timerCallback() override;
    void audioDeviceListChanged() override;

    AudioEngine& engine;
    ControlRegistry& registry;
    SettingsManager& settings;
    juce::OwnedArray<juce::AudioIODeviceType> types;
    std::unique_ptr<juce::AudioIODevice> device;
    Config config;
    bool running = false, retryWhenPresent = false;
    std::uint32_t lastCallbacks = 0;
    int stalledTicks = 0;
    double speedStartMs = 0.0;             // Tempoüberwachung; 0 = Messung noch nicht begonnen
    std::uint64_t speedStartFrames = 0;
};
}
