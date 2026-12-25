#include "AudioEngine.h"
#include "core/ControlCatalog.h"

namespace dj
{
AudioEngine::AudioEngine (ControlRegistry& r) : mixer (r), sound (r)
{
    for (int d = 0; d < numDecks; ++d)
    {
        decks[(size_t) d] = std::make_unique<DeckEngine> (r, d, tables);
        const auto n = juce::String (d + 1);
        r.markImplemented ("deck." + n + ".*");
        r.markImplemented ("mixer.ch." + n + ".*");
    }
    for (int u = 0; u < EffectsEngine::numUnits; ++u)
    {
        for (auto* what : { "type", "on", "mix", "param.*" })
            r.markImplemented (fxId (u, what));
        for (int d = 0; d < numDecks; ++d)
            r.markImplemented (fxId (u, "deck." + juce::String (d + 1)));
    }
    for (auto* id : { "mixer.crossfader", "mixer.crossfader.curve", "mixer.master", "mixer.booth", "mixer.phones", "mixer.cuemix", "mixer.limiter", "mixer.limiter.ceiling" })
        r.markImplemented (id);
    prepare (48000.0);
}

void AudioEngine::setRouting (const Routing& r) noexcept
{
    masterPair.store (r.master);
    phonesPair.store (r.phones == r.master ? -1 : r.phones);
    boothPair.store (r.booth == r.master || r.booth == r.phones ? -1 : r.booth);
    for (size_t d = 0; d < deckPairs.size(); ++d)
        deckPairs[d].store (r.decks[d]);
    mixer.external.store (r.external);
}


void AudioEngine::prepare (double sr)
{
    sampleRate = sr;
    for (auto& d : decks)
        d->prepare (sr);
    mixer.prepare (sr);
    sound.prepare (sr);
    testPair = -1;
    lastCallbackMs = 0.0;
}

void AudioEngine::process (float* const* outputs, int numOutputs, int numFrames) noexcept
{
    const juce::ScopedNoDenormals noDenormals;
    constexpr int maxBlock = MixerEngine::maxBlock;
    float deckBuffer[numDecks][2][maxBlock], master[2][maxBlock], booth[2][maxBlock], phones[2][maxBlock];
    const bool external = mixer.external.load (std::memory_order_relaxed);

    const auto write = [&] (int pair, const float (&source)[2][maxBlock], int offset, int n)
    {
        const int first = pair * 2;
        if (pair < 0 || first >= numOutputs)
            return;
        if (first + 1 >= numOutputs)    // Mono-Ausgang
        {
            if (outputs[first] != nullptr)
                for (int i = 0; i < n; ++i)
                    outputs[first][offset + i] = 0.5f * (source[0][i] + source[1][i]);
            return;
        }
        for (int ch = 0; ch < 2; ++ch)
            if (outputs[first + ch] != nullptr)
                std::copy_n (source[ch], n, outputs[first + ch] + offset);
    };

    for (int ch = 0; ch < numOutputs; ++ch)
        if (outputs[ch] != nullptr)
            std::fill_n (outputs[ch], numFrames, 0.0f);

    for (int offset = 0; offset < numFrames; offset += maxBlock)
    {
        const int n = juce::jmin (maxBlock, numFrames - offset);
        std::array<MixerEngine::Stereo, (size_t) numDecks> inputs;
        std::array<FxClock, (size_t) numDecks> clocks;

        // Erst Bedienung für alle, dann Sync am gemeinsamen Blockanfang, dann Audio.
        for (auto& d : decks)
            d->beginBlock();
        updateMaster();
        const auto masterBeat = decks[(size_t) masterDeck]->getBeat();
        for (int d = 0; d < numDecks; ++d)
            decks[(size_t) d]->follow (d != masterDeck && masterBeat.running ? &masterBeat : nullptr);

        for (size_t d = 0; d < (size_t) numDecks; ++d)
        {
            const auto beat = decks[d]->getBeat();
            clocks[d] = { beat.bpm, beat.position, beat.running };
            decks[d]->render (deckBuffer[d][0], deckBuffer[d][1], n);
            inputs[d] = { deckBuffer[d][0], deckBuffer[d][1] };
        }
        mixer.process (inputs, clocks, { master[0], master[1] }, { booth[0], booth[1] }, { phones[0], phones[1] }, n);
        if (external)
        {
            // Den fertigen Mix kennt dann nur der Hardware-Mixer, das Licht hört die Summe der Decks.
            for (int ch = 0; ch < 2; ++ch)
                for (int i = 0; i < n; ++i)
                {
                    master[ch][i] = 0.0f;
                    for (auto& d : deckBuffer) master[ch][i] += d[ch][i];
                }
            sound.process (master[0], master[1], n);
            for (size_t d = 0; d < (size_t) numDecks; ++d)
            {
                for (auto& channel : deckBuffer[d])
                    for (int i = 0; i < n; ++i)
                        channel[i] = juce::jlimit (-1.0f, 1.0f, channel[i]);
                write (deckPairs[d].load (std::memory_order_relaxed), deckBuffer[d], offset, n);
            }
            continue;
        }
        sound.process (master[0], master[1], n);
        write (masterPair.load (std::memory_order_relaxed), master, offset, n);
        write (boothPair.load (std::memory_order_relaxed), booth, offset, n);
        write (phonesPair.load (std::memory_order_relaxed), phones, offset, n);
    }

    for (auto& d : decks)
        d->publishPosition();
    addTestTone (outputs, numOutputs, numFrames);
}

void AudioEngine::updateMaster() noexcept
{
    // Master ist das laufende Deck. Drückt der DJ Sync am Master, während ein anderes läuft, soll dieses Deck folgen.
    const bool engaged = decks[(size_t) masterDeck]->takeSyncEngaged();
    if (! decks[(size_t) masterDeck]->isRunning() || engaged)
        for (int d = 0; d < numDecks; ++d)
            if (d != masterDeck && decks[(size_t) d]->isRunning())
            {
                masterDeck = d;
                break;
            }
    for (auto& d : decks)
        d->takeSyncEngaged();
    publishedMaster.store (masterDeck, std::memory_order_relaxed);
}

void AudioEngine::addTestTone (float* const* outputs, int numOutputs, int numFrames) noexcept
{
    if (const int request = testRequest.exchange (-1); request >= 0)
    {
        testPair = request;
        testFrame = 0;
    }
    if (testPair < 0)
        return;

    const auto toneFrames = (std::int64_t) (0.6 * sampleRate);
    for (int i = 0; i < numFrames; ++i, ++testFrame)
    {
        const auto part = testFrame / toneFrames;
        if (part >= 2)
        {
            testPair = -1;
            return;
        }
        const int channel = testPair * 2 + (int) part;
        const double t = (double) (testFrame % toneFrames) / (double) toneFrames;
        const float envelope = (float) juce::jlimit (0.0, 1.0, juce::jmin (t, 1.0 - t) * 30.0);
        if (channel < numOutputs && outputs[channel] != nullptr)
            outputs[channel][i] = juce::jlimit (-1.0f, 1.0f, outputs[channel][i]
                + 0.1f * envelope * (float) std::sin (2.0 * std::numbers::pi * 440.0 * (double) testFrame / sampleRate));
    }
}

void AudioEngine::audioDeviceAboutToStart (juce::AudioIODevice* device)
{
    prepare (device->getCurrentSampleRate());
    resetDropouts();
}

void AudioEngine::audioDeviceIOCallbackWithContext (const float* const*, int, float* const* out, int numOut, int n, const juce::AudioIODeviceCallbackContext&)
{
    const double start = juce::Time::getMillisecondCounterHiRes(), period = 1000.0 * n / sampleRate;

    // Aussetzer: Rechenzeit über dem Budget oder Callback deutlich zu spät (auch bei Treibern ohne eigenen Zähler).
    bool late = lastCallbackMs > 0.0 && start - lastCallbackMs > juce::jmax (period * 2.5, period + 15.0);
    lastCallbackMs = start;

    process (out, numOut, n);

    const double used = juce::Time::getMillisecondCounterHiRes() - start;
    late = late || used > period;
    if (late)
        dropouts.fetch_add (1, std::memory_order_relaxed);
    load.store (load.load (std::memory_order_relaxed) * 0.95f + 0.05f * (float) (used / period), std::memory_order_relaxed);
    frames.fetch_add ((std::uint64_t) n, std::memory_order_relaxed);
    callbacks.fetch_add (1, std::memory_order_relaxed);
}
}
