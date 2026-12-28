#include "TrackLoader.h"
#include "AudioDecoder.h"
#include "TrackAnalyzer.h"
#include "WaveformEngine.h"
#include "core/ControlCatalog.h"
#include "core/Text.h"

namespace dj
{
double audienceLevel (const ControlRegistry& r, AudioEngine& engine, int deck)
{
    if (engine.getMixer().external.load())
        return 1.0;
    const auto cross = curves::crossfader (r.get ("mixer.crossfader").get(), r.get ("mixer.crossfader.curve").get());
    return r.get (channelId (deck, "fader")).get() * curves::side (cross, r.get (channelId (deck, "xfader")).get());
}

bool PlayedDetector::update (bool audible, double seconds, double needed, std::int64_t now)
{
    if (counted)
        return false;
    if (! audible)
    {
        // Kurz auf den Master geraten und wieder weg: Beim echten Einsatz beginnt die Zählung neu.
        if ((silent += seconds) > 60.0) heard = 0.0;
        return false;
    }
    silent = 0.0;
    if (juce::exactlyEqual (heard, 0.0)) start = now;
    heard += seconds;
    return counted = heard >= needed;
}

TrackLoader::TrackLoader (AudioEngine& e, ControlRegistry& r, TrackStore* s) : engine (e), registry (r), store (s) { startTimer (200); }

TrackLoader::~TrackLoader()
{
    alive.reset();
    for (auto& s : slots)
        if (s.cancelled != nullptr)
            s.cancelled->store (true);
    pool.removeAllJobs (true, 10000);
    for (auto& s : slots)
        if (store != nullptr && s.track != nullptr && s.track->meta.revision.load() != s.savedRevision)
            store->save (*s.track);
}

void TrackLoader::timerCallback()
{
    for (int d = 0; d < AudioEngine::numDecks; ++d)
    {
        engine.deck (d).collectGarbage();
        auto& slot = slots[(size_t) d];
        if (store == nullptr || slot.track == nullptr)
            continue;

        if (const auto revision = slot.track->meta.revision.load(); revision != slot.savedRevision)
        {
            slot.savedRevision = revision;
            store->save (*slot.track);
        }

        // Vorhören bei geschlossenem Fader zählt nicht. Am Hardware-Mixer ist der Fader unbekannt, dort hilft nur eine längere Spielzeit.
        const double now = juce::Time::getMillisecondCounterHiRes(), seconds = juce::jlimit (0.0, 1.0, (now - slot.lastCheckMs) * 0.001);
        slot.lastCheckMs = now;
        const bool external = engine.getMixer().external.load();
        const bool audible = registry.get (deckId (d, "play")).isOn() && audienceLevel (registry, engine, d) >= 0.1
                             && (external || registry.get ("mixer.master").get() > 0.01);
        if (slot.played.update (audible, seconds, external ? 90.0 : 30.0, juce::Time::currentTimeMillis()))
            store->played (*slot.track, d, slot.played.getStart());
    }
}

juce::String TrackLoader::decode (const juce::File& file, const std::atomic<bool>& cancelled, const std::function<void (std::shared_ptr<Track>)>& onPlayable, const StoredTrack& known)
{
    juce::String error;
    std::shared_ptr<Track> track;
    try
    {
        const auto decoder = AudioDecoder::open (file, error);
        if (decoder == nullptr)
            return error;

        track = std::make_shared<Track> (file, decoder->sampleRate(), decoder->estimatedFrames());
        known.applyTo (*track);
        WaveformEngine waveform (*track);
        std::unique_ptr<TrackAnalyzer> analyzer;
        if (known.bpm <= 0.0 || known.key < 0)
            analyzer = std::make_unique<TrackAnalyzer> (track->sampleRate);
        constexpr int block = 16384;
        std::vector<float> l (block), r (block);
        bool announced = false;

        while (! cancelled.load())
        {
            const int n = decoder->read (l.data(), r.data(), block);
            if (n <= 0)
            {
                if (n < 0)
                    error = T8 ("Datei ist teilweise beschädigt, nur der lesbare Teil wurde geladen: ") + file.getFileName();
                break;
            }
            for (auto* channel : { &l, &r })
                for (int i = 0; i < n; ++i)
                    if (! std::isfinite ((*channel)[(size_t) i]))
                        (*channel)[(size_t) i] = 0.0f;      // sonst bliebe das EQ dauerhaft stumm

            if (! track->append (l.data(), r.data(), n))
            {
                error = T8 ("Track ist zu lang und wurde gekürzt: ") + file.getFileName();
                break;
            }
            waveform.process (l.data(), r.data(), n);
            if (analyzer != nullptr)
                analyzer->process (l.data(), r.data(), n);
            if (! announced && (double) track->framesReady() > track->sampleRate)
            {
                announced = true;
                onPlayable (track);
            }
        }

        if (cancelled.load())
            return {};
        waveform.flush();
        track->finish();
        if (track->framesReady() == 0)
            return T8 ("Datei enthält kein Audio: ") + file.getFileName();
        if (! announced)
            onPlayable (track);
        if (analyzer != nullptr)
        {
            const auto result = analyzer->finish();
            auto& meta = track->meta;
            if (meta.bpm.load() <= 0.0 && result.bpm > 0.0)     // zwischenzeitliche Handeingabe hat Vorrang
            {
                meta.firstBeat = result.firstBeat;
                meta.bpm = result.bpm;
            }
            if (meta.key.load() < 0)
                meta.key = result.key;
            meta.changed();
        }
    }
    catch (const std::bad_alloc&)
    {
        if (track != nullptr)
            track->finish();
        return "Zu wenig Arbeitsspeicher: " + file.getFileName();
    }
    return error;
}

void TrackLoader::rename (std::int64_t id, const juce::String& title, const juce::String& artist)
{
    for (auto& s : slots)
        if (s.track != nullptr && s.track->libraryId == id && id != 0)
        {
            s.track->title = title;
            s.track->artist = artist;
        }
}

void TrackLoader::assign (int deck, std::shared_ptr<Track> track)
{
    auto& slot = slots[(size_t) deck];
    // Änderungen kurz vor dem Wechsel hat der Timer womöglich noch nicht gespeichert.
    if (store != nullptr && slot.track != nullptr && slot.track != track && slot.track->meta.revision.load() != slot.savedRevision)
        store->save (*slot.track);
    slot.track = track;
    slot.savedRevision = track->meta.revision.load();
    slot.played = {};
    engine.deck (deck).setTrack (std::move (track));
}

void TrackLoader::analyzeAgain (int deck)
{
    const auto track = getTrack (deck);
    if (track == nullptr || ! track->isComplete())
        return;
    pool.addJob ([this, track, weak = std::weak_ptr<bool> (alive)]
    {
        TrackAnalyzer analyzer (track->sampleRate);
        for (std::int64_t i = 0; i < track->framesReady();)
        {
            if (weak.expired())
                return;
            const int n = (int) juce::jmin (track->framesReady() - i, (std::int64_t) 16384, Track::chunkFrames - (i & (Track::chunkFrames - 1)));
            analyzer.process (track->read (0, i), track->read (1, i), n);
            i += n;
        }
        const auto result = analyzer.finish();
        if (result.bpm > 0.0)
        {
            track->meta.firstBeat = result.firstBeat;
            track->meta.bpm = result.bpm;
        }
        track->meta.key = result.key;
        track->meta.changed();
        juce::MessageManager::callAsync ([this, weak, bpm = result.bpm, track]
        {
            if (weak.lock() != nullptr && onMessage)
                onMessage (track->title + ": " + (bpm > 0.0 ? juce::String (bpm, 2) + " BPM" : T8 ("kein stabiles Tempo gefunden")));
        });
    });
}

void TrackLoader::load (int deck, const juce::File& file)
{
    const auto message = [this] (const juce::String& m) { if (onMessage) onMessage (m); };
    if (deck < 0 || deck >= AudioEngine::numDecks)
        return;
    if (registry.get (deckId (deck, "play")).isOn())
        return message ("Deck " + deckLetter (deck) + T8 (" läuft – zum Laden erst anhalten."));
    if (! AudioDecoder::isSupported (file))
        return message (T8 ("Dateiformat wird nicht unterstützt: ") + file.getFileName());

    auto& slot = slots[(size_t) deck];
    if (slot.cancelled != nullptr)
        slot.cancelled->store (true);

    // Liegt die Datei schon auf dem anderen Deck, teilen sich beide Audio, Grid und Cues.
    for (auto& other : slots)
        if (&other != &slot && other.track != nullptr && other.track->isComplete() && ! other.loading && other.track->file == file)
        {
            slot.loading = false;
            return assign (deck, other.track);
        }

    for (auto& s : slots)
        if (store != nullptr && s.track != nullptr && s.track->meta.revision.load() != s.savedRevision)
        {
            s.savedRevision = s.track->meta.revision.load();
            store->save (*s.track);
        }
    const auto known = store != nullptr ? store->lookup (file) : StoredTrack();
    auto cancelled = std::make_shared<std::atomic<bool>> (false);
    slot.cancelled = cancelled;
    slot.loading = true;

    // Ergebnisse gelten nur, wenn inzwischen nichts Neueres geladen wurde.
    const auto post = [this, weak = std::weak_ptr<bool> (alive), cancelled] (std::function<void()> f)
    {
        juce::MessageManager::callAsync ([weak, cancelled, f = std::move (f)] { if (weak.lock() != nullptr && ! cancelled->load()) f(); });
    };

    pool.addJob ([this, deck, file, cancelled, post, known]
    {
        const auto error = decode (file, *cancelled, [&] (std::shared_ptr<Track> track)
        {
            post ([this, deck, track]
            {
                if (registry.get (deckId (deck, "play")).isOn())
                {
                    slots[(size_t) deck].cancelled->store (true);
                    slots[(size_t) deck].loading = false;
                    if (onMessage) onMessage ("Deck " + deckLetter (deck) + T8 (" wurde inzwischen gestartet – Laden abgebrochen."));
                    return;
                }
                assign (deck, track);
            });
        }, known);
        post ([this, deck, error]
        {
            slots[(size_t) deck].loading = false;
            if (error.isNotEmpty() && onMessage) onMessage (error);
        });
    });
}
}
