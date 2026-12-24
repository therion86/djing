#include "NowPlaying.h"
#include "core/ControlCatalog.h"
#include "core/Text.h"
#include "library/MusicLibrary.h"
#include "audio/MixerEngine.h"

namespace dj
{
static constexpr double audible = 0.02;

int NowPlayingSelector::update (const Decks& decks, double seconds)
{
    if (pinned >= 0)
    {
        const auto& d = decks[(size_t) pinned];
        wasAudible = wasAudible || (d.playing && d.level >= audible);
        // Der Titel darf schon vor dem Einblenden gewählt werden; danach gilt Ausblenden als Ende.
        const bool over = ! d.playing || (wasAudible && d.level < audible);
        gone = over ? gone + seconds : 0.0;
        if (gone < (d.playing ? 3.0 : 1.0))
        {
            current = pinned;
            waiting = 0.0;
            return current;
        }
        pin (-1);
    }
    return automatic (decks, seconds);
}

int NowPlayingSelector::automatic (const Decks& decks, double seconds)
{
    const auto level = [&decks] (int d) { const auto& x = decks[(size_t) d]; return x.playing ? x.level : 0.0; };
    int best = 0;
    for (int d = 1; d < numDecks; ++d)
        if (level (d) > level (best))
            best = d;
    const double top = level (best), now = current >= 0 ? level (current) : 0.0;

    // Im Übergang bleibt der bisherige Titel stehen, bis der neue deutlich überwiegt.
    double patience = -1.0;
    if (top < audible)                            patience = current >= 0 ? 5.0 : -1.0;
    else if (current < 0)                         patience = 0.0;
    else if (best != current && now < audible)    patience = 0.5;
    else if (best != current && top > now * 1.4)  patience = 2.0;

    if (patience < 0.0)
    {
        waiting = 0.0;
        return current;
    }
    waiting += seconds;
    if (waiting >= patience)
    {
        current = top < audible ? -1 : best;
        waiting = 0.0;
    }
    return current;
}

NowPlaying::NowPlaying (ControlRegistry& r, AudioEngine& e, TrackLoader& l, MusicLibrary& m, SettingsManager& s)
    : registry (r), engine (e), loader (l), library (m), settings (s)
{
    const auto number = [&s] (const char* key, double fallback, double min, double max) { return juce::jlimit (min, max, (double) s.get (key, fallback)); };
    const auto path = s.get ("nowplaying.background", {}).toString();
    look.background = juce::File::isAbsolutePath (path) ? juce::File (path) : juce::File();
    look.fill = s.get ("nowplaying.fill", true);
    look.dim = number ("nowplaying.dim", look.dim, 0.0, 0.9);
    look.textSize = number ("nowplaying.size", look.textSize, 0.4, 2.0);
    look.textColour = juce::Colour::fromString (s.get ("nowplaying.colour", look.textColour.toString()).toString()).withAlpha (1.0f);
    look.vertical = (int) number ("nowplaying.vertical", look.vertical, 0.0, 2.0);
    look.horizontal = (int) number ("nowplaying.horizontal", look.horizontal, 0.0, 2.0);
    look.cover = s.get ("nowplaying.cover", true);
    look.singleLine = s.get ("nowplaying.singleline", false);

    window.onMessage = [this] (const juce::String& text) { if (onMessage) onMessage (text); };
    window.onCloseRequest = [this] { registry.get ("nowplaying.on").set (0.0); };
    window.setLook (look);
    registry.markImplemented ("nowplaying.on");
    subscription = registry.subscribe ("nowplaying.on", [this] (double v) { apply (v >= 0.5); });
    for (int d = 0; d < AudioEngine::numDecks; ++d)
    {
        const auto id = deckId (d, "title");
        registry.markImplemented (id);
        pinSubscriptions.push_back (registry.subscribe (id, [this, d] (double v) { pinDeck (d, v >= 0.5); }));
    }
    startTimer (100);

}

NowPlaying::~NowPlaying() { alive.reset(); }

void NowPlaying::setLook (const OutputLook& l)
{
    look = l;
    settings.set ("nowplaying.background", l.background.getFullPathName());
    settings.set ("nowplaying.fill", l.fill);
    settings.set ("nowplaying.dim", l.dim);
    settings.set ("nowplaying.size", l.textSize);
    settings.set ("nowplaying.colour", l.textColour.toString());
    settings.set ("nowplaying.vertical", l.vertical);
    settings.set ("nowplaying.horizontal", l.horizontal);
    settings.set ("nowplaying.cover", l.cover);
    settings.set ("nowplaying.singleline", l.singleLine);
    window.setLook (l);
}

juce::String NowPlaying::getMonitor() const
{
    if (const auto saved = settings.get ("nowplaying.monitor", {}).toString(); saved.isNotEmpty())
        return saved;
    // Vorgabe: bevorzugt ein Nebenbildschirm im Querformat (Beamer, Fernseher)
    juce::String name;
    for (auto& m : MonitorInfo::all())
        if (! m.primary && (name.isEmpty() || m.bounds.getWidth() > m.bounds.getHeight()))
            name = m.name;
    return name;
}

void NowPlaying::setMonitor (const juce::String& name)
{
    settings.set ("nowplaying.monitor", name);
    if (window.isOpen())
        window.open (name);
}

void NowPlaying::apply (bool on)
{
    if (! on)
        return window.close();
    const auto monitor = getMonitor();
    if (monitor.isEmpty())
    {
        registry.get ("nowplaying.on").set (0.0);
        if (onMessage) onMessage (T8 ("Kein zweiter Bildschirm gefunden. Auswahl unter Einstellungen → Titelanzeige."));
        return;
    }
    if (! window.isOpen())
        window.open (monitor);
}

void NowPlaying::releasePin()
{
    selector.pin (-1);
    pinnedTrack = nullptr;
    for (int d = 0; d < AudioEngine::numDecks; ++d)
        registry.get (deckId (d, "title")).set (0.0);
}

void NowPlaying::pinDeck (int deck, bool on)
{
    if (! on)
    {
        if (selector.getPinned() == deck)
            releasePin();
        return;
    }
    if (selector.getPinned() == deck)
        return;
    if (! registry.get (deckId (deck, "play")).isOn() || loader.getTrack (deck) == nullptr)
    {
        registry.get (deckId (deck, "title")).set (0.0);
        if (onMessage) onMessage ("Deck " + deckLetter (deck) + T8 (" läuft nicht – der Titel lässt sich erst bei laufendem Deck festlegen."));
        return;
    }
    releasePin();
    registry.get (deckId (deck, "title")).set (1.0);
    selector.pin (deck);
    pinnedTrack = loader.getTrack (deck);
}

void NowPlaying::setText (const OutputText& t)
{
    text = t;
    ++textRevision;
    window.setText (t);
}

void NowPlaying::showSample()
{
    if (track != nullptr)
        return;
    setText ({ "Interpret", "Titel des Tracks", {} });
    sampleUntil = juce::Time::getMillisecondCounterHiRes() + 8000.0;
}

void NowPlaying::show (const std::shared_ptr<Track>& t)
{
    track = t;
    sampleUntil = 0.0;
    if (t == nullptr)
        return setText ({});
    setText ({ t->artist, t->title, {} });
    library.loadCover (t->file, [this, t, weak = std::weak_ptr<bool> (alive)] (juce::Image image)
    {
        if (weak.lock() != nullptr && track == t && image.isValid())
            setText ({ t->artist, t->title, image });
    });
}

void NowPlaying::timerCallback()
{
    const double now = juce::Time::getMillisecondCounterHiRes(), seconds = juce::jlimit (0.0, 1.0, (now - lastMs) * 0.001);
    lastMs = now;
    const auto cross = curves::crossfader (registry.get ("mixer.crossfader").get(), registry.get ("mixer.crossfader.curve").get());
    // Am Hardware-Mixer sind die Faderstellungen unbekannt: Der Titel wechselt dann, wenn der laufende Track endet, oder per TITEL.
    const bool external = engine.getMixer().external.load();
    NowPlayingSelector::Decks decks {};
    for (int d = 0; d < AudioEngine::numDecks; ++d)
        decks[(size_t) d] = { registry.get (deckId (d, "play")).isOn() && loader.getTrack (d) != nullptr,
                              external ? 1.0 : registry.get (channelId (d, "fader")).get() * curves::side (cross, registry.get (channelId (d, "xfader")).get()) };

    const int pinned = selector.getPinned();
    if (pinned >= 0 && loader.getTrack (pinned) != pinnedTrack)
        releasePin();
    const int deck = shownDeck = selector.update (decks, seconds);
    if (pinned >= 0 && selector.getPinned() < 0)
        releasePin();           // Track ist vorbei: Taste erlischt, Automatik übernimmt
    if (deck < 0)
    {
        if (track != nullptr)
            show (nullptr);
        else if (sampleUntil > 0.0 && now > sampleUntil)
        {
            sampleUntil = 0.0;
            setText ({});
        }
        return;
    }
    // Ein nur geladener, noch nicht laufender Track wird nicht angekündigt.
    if (decks[(size_t) deck].playing)
        if (const auto t = loader.getTrack (deck); t != track)
            show (t);
}
}
