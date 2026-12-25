#pragma once
#include <juce_audio_devices/juce_audio_devices.h>
#include "DeckEngine.h"
#include "MixerEngine.h"
#include "SoundLevels.h"

namespace dj
{
/** Verbindet Decks und Mixer mit den Ausgangskanälen des Audiogeräts. */
class AudioEngine : public juce::AudioIODeviceCallback
{
public:
    static constexpr int numDecks = MixerEngine::numChannels;

    explicit AudioEngine (ControlRegistry&);

    DeckEngine& deck (int i) { return *decks[(size_t) i]; }
    MixerEngine& getMixer()  { return mixer; }
    const SoundLevels& getSound() const { return sound; }

    int getMasterDeck() const noexcept { return publishedMaster.load(); }

    /** Kanalpaar 0 = Ausgang 1/2, 1 = 3/4 ...; -1 = aus. */
    struct Routing
    {
        int master = 0, phones = -1, booth = -1;
        bool external = false;              // Decks einzeln an einen Hardware-Mixer statt Master, Booth und Kopfhörer
        std::array<int, 4> decks { 0, 1, 2, 3 };
    };
    void setRouting (const Routing&) noexcept;

    /** Leiser Testton (440 Hz), 0,6 s auf jedem Kanal des Paars nacheinander. */
    void playTestTone (int pair) noexcept { testRequest.store (pair); }

    void prepare (double sampleRate);
    void process (float* const* outputs, int numOutputs, int numFrames) noexcept;

    struct Stats { std::uint32_t callbacks = 0; std::uint64_t frames = 0; int dropouts = 0; float load = 0.0f; };
    Stats getStats() const noexcept { return { callbacks.load(), frames.load(), dropouts.load(), load.load() }; }
    void resetDropouts() noexcept   { dropouts.store (0); }

private:
    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const*, int, int, const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}
    void updateMaster() noexcept;
    void addTestTone (float* const* outputs, int numOutputs, int numFrames) noexcept;

    const dsp::SincTables tables;
    std::array<std::unique_ptr<DeckEngine>, (size_t) numDecks> decks;
    MixerEngine mixer;
    SoundLevels sound;
    std::atomic<int> masterPair { 0 }, phonesPair { -1 }, boothPair { -1 }, testRequest { -1 };
    std::array<std::atomic<int>, (size_t) numDecks> deckPairs {};
    int masterDeck = 0;                     // Tempo-Master für Sync
    int testPair = -1;
    std::int64_t testFrame = 0;
    double sampleRate = 48000.0, lastCallbackMs = 0.0;

    std::atomic<int> publishedMaster { 0 };
    std::atomic<std::uint32_t> callbacks { 0 };
    std::atomic<std::uint64_t> frames { 0 };
    std::atomic<int> dropouts { 0 };
    std::atomic<float> load { 0.0f };
};
}
