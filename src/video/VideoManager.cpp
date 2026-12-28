#include "VideoManager.h"
#include "audio/AudioAlign.h"
#include "audio/AudioDecoder.h"
#include "core/Text.h"
#include "library/MusicLibrary.h"

namespace dj
{
VideoManager::VideoManager (ControlRegistry& r, AudioEngine& a, TrackLoader& l, MusicLibrary& m, SettingsManager& s, NowPlaying& n)
    : registry (r), loader (l), library (m), settings (s), nowPlaying (n), engine (r, a)
{
    const auto file = [&s] (const char* key) { const auto p = s.get (key, {}).toString(); return juce::File::isAbsolutePath (p) ? juce::File (p) : juce::File(); };
    scene.fallback = file ("video.fallback");
    scene.height = juce::jlimit (480, 4096, (int) s.get ("video.height", 1080));
    scene.width = juce::jlimit (480, 7680, (int) s.get ("video.width", scene.height * 16 / 9));
    mapping_ = Mapping::fromVar (s.get ("video.mapping", {}));
    if (! s.contains ("video.mapping"))
        mapping_.screens[0].monitor = s.get ("video.monitor", {}).toString();      // aus früheren Versionen
    preset = s.get ("video.mapping.preset", {}).toString();
    if (const auto* list = s.get ("video.mapping.presets", {}).getArray())
        for (auto& v : *list)
            if (const auto name = v["name"].toString(); name.isNotEmpty())
                presets.emplace_back (name, Mapping::fromVar (v["mapping"]));
    scene.shiftMs = juce::jlimit (-500.0, 500.0, (double) s.get ("video.shift", 0.0));
    folder = file ("video.folder");
    if (const auto* list = s.get ("video.clips", {}).getArray())
        for (auto& v : *list)
        {
            const int row = v["row"], col = v["col"];
            const auto path = v["file"].toString();
            if (row >= 0 && row < numVideoLayers && col >= 0 && col < numClipColumns && juce::File::isAbsolutePath (path))
                clips[(size_t) row][(size_t) col] = { juce::File (path), v["in"], v["out"], v["loop"], juce::jlimit (0, 64, (int) v["beats"]), juce::jlimit (0.1, 4.0, (double) v["speed"]) };
        }

    registry.markImplemented ("video.*");
    engine.onMessage = [this] (const juce::String& t) { report (t); };
    for (int row = 0; row < numVideoLayers; ++row)
    {
        for (int col = 0; col < numClipColumns; ++col)
            subscriptions.push_back (r.subscribe (clipId (row, col), [this, row, col] (double v)
            {
                if (v < 0.5)
                    return;
                if (getClip (row, col).isEmpty())
                    return;
                if (! registry.get ("video.output").isOn() && ! registry.get ("ui.show.video").isOn())
                    report (T8 ("Clips laufen nur, solange die Video-Sektion oder die Videoausgabe eingeschaltet ist."));
                engine.trigger (row, col);
            }));
        subscriptions.push_back (r.subscribe (layerId (row, "clear"), [this, row] (double v) { if (v >= 0.5) engine.trigger (row, -1); }));
    }
    subscriptions.push_back (r.subscribe ("video.next", [this] (double v) { if (v >= 0.5) nextVideo(); }));
    subscriptions.push_back (r.subscribe ("video.mapping.next", [this] (double v) { if (v >= 0.5) stepPreset (1); }));
    subscriptions.push_back (r.subscribe ("video.mapping.prev", [this] (double v) { if (v >= 0.5) stepPreset (-1); }));
    subscriptions.push_back (r.subscribe ("mixer.crossfader", [this] (double v) { if (registry.get ("video.crossfader.link").isOn()) registry.get ("video.crossfader").set (v); }));
    subscriptions.push_back (r.subscribe ("video.crossfader.link", [this] (double v) { if (v >= 0.5) registry.get ("video.crossfader").set (registry.get ("mixer.crossfader").get()); }));
    subscriptions.push_back (r.subscribe ("video.strobe", [this] (double v)
    {
        if (v >= 0.5) report (T8 ("Stroboskop ist an. Achtung: Schnelle Lichtblitze können epileptische Anfälle auslösen."));
    }));
    subscriptions.push_back (r.subscribe ("video.output", [this] (double v) { outputSwitched (v >= 0.5); }));
    subscriptions.push_back (r.subscribe ("nowplaying.on", [this] (double v)
    {
        // Beide Fenster auf demselben Bildschirm würden sich verdecken: Der Titel kommt dann ins Videobild.
        if (v < 0.5 || ! registry.get ("video.output").isOn() || ! usesMonitor (nowPlaying.getMonitor()))
            return;
        registry.get ("nowplaying.on").set (0.0);
        registry.get ("video.titles").set (1.0);
        report (T8 ("Auf diesem Bildschirm läuft die Videoausgabe – der Titel erscheint im Videobild."));
    }));
    rescanFolder();
    timerCallback();
    startTimer (100);
}

VideoManager::~VideoManager()
{
    alive.reset();
    *stop = true;
    stopTimer();
    pool.removeAllJobs (true, 10000);
    fitPool.removeAllJobs (true, 10000);
}

void VideoManager::outputSwitched (bool on)
{
    if (! on)
        return;
    bool any = false;
    for (int i = 0; i < (int) mapping_.screens.size(); ++i)
        any = any || (mapping_.screens[(size_t) i].enabled && getMonitor (i).isNotEmpty());
    if (! any)
    {
        registry.get ("video.output").set (0.0);
        return report (T8 ("Kein zweiter Bildschirm gefunden. Auswahl unter Einstellungen → Video."));
    }
    if (registry.get ("nowplaying.on").isOn() && usesMonitor (nowPlaying.getMonitor()))
    {
        registry.get ("nowplaying.on").set (0.0);
        registry.get ("video.titles").set (1.0);
        report (T8 ("Titelanzeige und Video nutzen denselben Bildschirm – der Titel erscheint jetzt im Videobild."));
    }
}

//==============================================================================
void VideoManager::setClip (int layer, int column, const VideoClip& c)
{
    clips[(size_t) layer][(size_t) column] = c;
    saveClips();
}

void VideoManager::setClips (int layer, int column, const juce::Array<juce::File>& files)
{
    int used = 0;
    for (auto& f : files)
    {
        if (! isVisualFile (f))
            continue;
        // Die Zielzelle wird ersetzt, weitere Dateien gehen in freie Zellen rechts daneben.
        while (used > 0 && column < numClipColumns && ! getClip (layer, column).isEmpty())
            ++column;
        if (column >= numClipColumns)
            break;
        clips[(size_t) layer][(size_t) column] = {};
        clips[(size_t) layer][(size_t) column].file = f;
        ++used;
    }
    if (used < files.size())
        report (used == 0 ? T8 ("Kein unterstütztes Video oder Bild.") : T8 ("Nicht alle Dateien passten in diese Reihe."));
    if (used > 0)
        saveClips();
}

void VideoManager::swapClips (int la, int ca, int lb, int cb)
{
    std::swap (clips[(size_t) la][(size_t) ca], clips[(size_t) lb][(size_t) cb]);
    saveClips();
}

void VideoManager::saveClips()
{
    juce::Array<juce::var> list;
    for (int row = 0; row < numVideoLayers; ++row)
        for (int col = 0; col < numClipColumns; ++col)
            if (const auto& c = getClip (row, col); ! c.isEmpty())
            {
                auto* o = new juce::DynamicObject();
                o->setProperty ("row", row);
                o->setProperty ("col", col);
                o->setProperty ("file", c.file.getFullPathName());
                o->setProperty ("in", c.in);
                o->setProperty ("out", c.out);
                o->setProperty ("loop", c.loop);
                o->setProperty ("beats", c.beats);
                o->setProperty ("speed", c.speed);
                list.add (o);
            }
    settings.set ("video.clips", list);
    publish();
}

//==============================================================================
juce::String VideoManager::normalised (const juce::String& name)
{
    // "Artist - Titel (Official Video) [4K]" und "artist_titel" sollen zusammenfinden.
    juce::String out;
    int depth = 0;
    // toLowerCase() von JUCE lässt unter Windows Umlaute stehen.
    std::wstring lower (name.toWideCharPointer());
    CharLowerBuffW (lower.data(), (DWORD) lower.size());
    const juce::String text (lower.c_str());
    for (auto p = text.getCharPointer(); ! p.isEmpty(); ++p)
    {
        const auto ch = *p;
        if (ch == '(' || ch == '[')                        { ++depth; continue; }
        if (ch == ')' || ch == ']')                        { depth = juce::jmax (0, depth - 1); continue; }
        if (depth > 0)                                     continue;
        if (juce::CharacterFunctions::isLetterOrDigit (ch)) out += ch;
        else if (! out.endsWithChar (' '))                 out += ' ';
    }
    out = out.trim();
    return out.isNotEmpty() || ! name.containsAnyOf ("([") ? out : normalised (name.removeCharacters ("()[]"));
}

std::map<juce::String, juce::File> VideoManager::indexFolder (const juce::File& dir, const std::atomic<bool>& stopped)
{
    std::map<juce::String, juce::File> found;
    for (const auto& e : juce::RangedDirectoryIterator (dir, true, "*", juce::File::findFiles))
    {
        if (stopped)
            break;
        if (isVideoFile (e.getFile()))
            found.try_emplace (normalised (e.getFile().getFileNameWithoutExtension()), e.getFile());
    }
    found.erase (juce::String());
    return found;
}

static juce::File findByName (const juce::File& song, const juce::String& artist, const juce::String& title, const std::map<juce::String, juce::File>& index)
{
    // Nur der Titel allein wäre zu ungenau.
    juce::StringArray names { VideoManager::normalised (song.getFileNameWithoutExtension()) };
    if (artist.isNotEmpty() && title.isNotEmpty())
        names.addArray ({ VideoManager::normalised (artist + " - " + title), VideoManager::normalised (title + " - " + artist) });
    for (const auto& name : names)
        if (const auto it = index.find (name); it != index.end())
            return it->second;
    return {};
}

juce::File VideoManager::findVideoFor (const juce::File& song, const juce::String& artist, const juce::String& title, const std::map<juce::String, juce::File>& index)
{
    for (auto* extension : { "mp4", "m4v", "mov", "mkv", "avi", "wmv", "webm" })
        if (const auto f = song.withFileExtension (extension); f != song && f.existsAsFile())
            return f;
    if (isVideoFile (song) && makeThumbnail (song, 16, 9).isValid())        // mp4 kann auch nur Ton enthalten
        return song;
    return findByName (song, artist, title, index);
}

std::function<juce::File (const LibraryTrack&)> VideoManager::getFinder() const
{
    return [names = index] (const LibraryTrack& t)
    {
        static const std::map<juce::String, juce::File> none;
        return findVideoFor (t.file(), t.stored.artist, t.stored.title, names != nullptr ? *names : none);
    };
}

void VideoManager::findMatches()
{
    // Für das V in der Bibliothek: dieselben Regeln wie findVideoFor, aber jeder Ordner wird nur einmal gelesen.
    struct Song { std::int64_t id; juce::File file; juce::String artist, title; };
    std::vector<Song> songs;
    for (const auto id : library.query (MusicLibrary::View::all, 0, {}, (MusicLibrary::Column) 0, true))
        if (auto* t = library.find (id); t != nullptr && ! t->missing)
            songs.push_back ({ id, t->file(), t->stored.artist, t->stored.title });
    matching = true;
    matchAgain = false;
    matchedTracks = library.size();
    pool.addJob ([this, weak = std::weak_ptr<bool> (alive), stopped = stop, songs = std::move (songs), names = index, own = ownPicture]
    {
        static const std::map<juce::String, juce::File> none;
        std::map<juce::String, std::set<juce::String>> folders;        // Ordner -> Videodateien in Kleinbuchstaben
        std::unordered_set<std::int64_t> found;
        for (auto& s : songs)
        {
            if (*stopped) return;
            const auto parent = s.file.getParentDirectory();
            const auto [it, fresh] = folders.try_emplace (parent.getFullPathName());
            if (fresh)
                for (const auto& e : juce::RangedDirectoryIterator (parent, false, "*", juce::File::findFiles))
                {
                    if (*stopped) return;
                    if (isVideoFile (e.getFile())) it->second.insert (e.getFile().getFileName().toLowerCase());
                }
            const auto self = s.file.getFileName().toLowerCase(), stem = s.file.getFileNameWithoutExtension().toLowerCase();
            bool any = false;
            for (auto* extension : { ".mp4", ".m4v", ".mov", ".mkv", ".avi", ".wmv", ".webm" })
                any = any || (stem + extension != self && it->second.contains (stem + extension));
            any = any || findByName (s.file, s.artist, s.title, names != nullptr ? *names : none) != juce::File();
            if (! any && isVideoFile (s.file))
            {
                const auto path = s.file.getFullPathName();
                const auto known = own->find (path);
                // Dateien, die nur in der Cloud liegen, würde das Öffnen herunterladen.
                const auto attributes = GetFileAttributesW (path.toWideCharPointer());
                if (known != own->end()) any = known->second;
                else if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & (0x00400000 | FILE_ATTRIBUTE_OFFLINE)) == 0)
                    any = (*own)[path] = makeThumbnail (s.file, 16, 9).isValid();
            }
            if (any) found.insert (s.id);
        }
        juce::MessageManager::callAsync ([this, weak, found = std::move (found)]
        {
            if (weak.lock() == nullptr) return;
            matching = false;
            library.setFoundVideos (found);
        });
    });
}

static bool sameSources (const std::vector<SongVideo>& a, const std::vector<SongVideo>& b)
{
    return std::equal (a.begin(), a.end(), b.begin(), b.end(), [] (auto& x, auto& y) { return x.sameSource (y); });
}

SongVideo VideoManager::fitted (std::int64_t track, const juce::File& song, const SongVideo& v)
{
    if (! v.isUntouched() || ! isVideoFile (v.file) || v.file == song) return v;
    const auto key = fitKey (song, v.file);
    if (! fits.contains (key) && track != 0)
        if (const auto known = library.getVideoFit (track, v.file)) fits[key] = *known;
    if (const auto it = fits.find (key); it != fits.end())
    {
        auto result = it->second;
        result.loop = v.loop;
        return result;
    }
    startFit (track, song, v.file);
    return v;
}

void VideoManager::fitAgain (std::int64_t track, const juce::File& song, const juce::File& video)
{
    fits.erase (fitKey (song, video));
    startFit (track, song, video);
}

void VideoManager::startFit (std::int64_t track, const juce::File& song, const juce::File& file)
{
    const auto key = fitKey (song, file);
    if (! fitting.insert (key).second) return;
    fitPool.addJob ([this, weak = std::weak_ptr<bool> (alive), halt = stop, track, song, file, key]
    {
        const MediaFoundationScope mf;
        juce::String error;
        const auto a = AudioSketch::read (song, *halt, error), b = AudioSketch::read (file, *halt, error);
        const auto found = alignAudio (a, b, *halt);
        if (halt->load()) return;
        SongVideo v { file };
        v.fit = found.parts.empty() ? SongVideo::Fit::none : SongVideo::Fit::automatic;
        if (! found.parts.empty())
        {
            v.speed = found.speed;
            v.offset = found.parts[0].song - found.parts[0].video / found.speed;
            for (size_t i = 1; i < found.parts.size(); ++i) v.cuts.push_back ({ found.parts[i].song, found.parts[i].video });
        }
        juce::MessageManager::callAsync ([this, weak, track, v, key]
        {
            if (weak.lock() == nullptr) return;
            fitting.erase (key);
            fits[key] = v;
            if (track != 0) library.setVideoFit (track, v);
            report (v.fit == SongVideo::Fit::automatic ? T8 ("Video an den Song angepasst: ") + v.file.getFileNameWithoutExtension()
                                                       : T8 ("Song im Video nicht wiedergefunden, es startet mit dem Song: ") + v.file.getFileNameWithoutExtension());
            for (int d = 0; d < numDecks; ++d)
                if (decks[(size_t) d].track != nullptr && decks[(size_t) d].track->libraryId == track) resolve (d);
            sendChangeMessage();
        });
    });
}

void VideoManager::readPeaks (const juce::File& song, const juce::File& video, std::function<void (Peaks, Peaks)> done)
{
    pool.addJob ([weak = std::weak_ptr<bool> (alive), halt = stop, song, video, done]
    {
        const MediaFoundationScope mf;
        juce::String error;
        auto a = AudioSketch::read (song, *halt, error).peaks, b = AudioSketch::read (video, *halt, error).peaks;
        juce::MessageManager::callAsync ([weak, done, a = std::move (a), b = std::move (b)] { if (weak.lock() != nullptr) done (a, b); });
    });
}

void VideoManager::showVideo (int d, int i)
{
    if (std::exchange (scene.decks[(size_t) d].skip, i) != i) publish();
}

void VideoManager::keepOverride (int d)
{
    auto& deck = decks[(size_t) d];
    if (deck.track == nullptr || deck.track->libraryId == 0 || deck.override_ == juce::File()) return;
    auto videos = library.getVideos (deck.track->libraryId).value_or (std::vector<SongVideo>());
    SongVideo front { deck.override_ };
    if (const auto it = std::find_if (videos.begin(), videos.end(), [&] (auto& v) { return v.file == deck.override_; }); it != videos.end())
    {
        front = *it;
        videos.erase (it);
    }
    videos.insert (videos.begin(), front);
    deck.override_ = juce::File();
    library.setVideos (deck.track->libraryId, videos);
    resolve (d);
}

void VideoManager::assignToDeck (int d, const juce::File& f)
{
    setOverride (d, f);
    auto& deck = decks[(size_t) d];
    if (deck.track == nullptr || deck.track->libraryId == 0 || deck.override_ != f || ! isVideoFile (f)) return;
    keepOverride (d);
    report (T8 ("Video gehört jetzt fest zu diesem Song: ") + deck.track->title);
}

void VideoManager::removeFromSong (int d, const juce::File& f)
{
    const auto& deck = decks[(size_t) d];
    if (deck.track == nullptr) return;
    auto videos = library.getVideos (deck.track->libraryId);
    if (! videos.has_value() || std::erase_if (*videos, [&f] (auto& v) { return v.file == f; }) == 0) return;
    library.setVideos (deck.track->libraryId, videos->empty() ? std::nullopt : videos);
    resolve (d);
}

void VideoManager::resolve (int d)
{
    auto& deck = decks[(size_t) d];
    const int job = ++deck.job;
    deck.libraryRevision = library.getVideoRevision();
    const auto previous = deck.state;
    deck.state = {};
    if (deck.track != nullptr)
    {
        const auto assigned = library.getVideos (deck.track->libraryId);
        if (deck.override_ != juce::File())
        {
            deck.state.videos = { SongVideo { deck.override_ } };
            deck.state.origin = Origin::override_;
        }
        else if (assigned.has_value())
        {
            deck.state.videos = *assigned;
            deck.state.origin = assigned->empty() ? Origin::none : Origin::assigned;
        }
        else
        {
            // Bis die Suche fertig ist, bleibt das bisherige Ergebnis desselben Tracks stehen.
            if (previous.origin == Origin::automatic) deck.state = previous;
            deck.state.searching = true;
            const juce::File song = deck.track->file;
            const auto artist = deck.track->artist, title = deck.track->title;
            pool.addJob ([this, weak = std::weak_ptr<bool> (alive), d, job, song, artist, title, names = index]
            {
                static const std::map<juce::String, juce::File> none;
                const auto found = findVideoFor (song, artist, title, names != nullptr ? *names : none);
                juce::MessageManager::callAsync ([this, weak, d, job, found]
                {
                    if (weak.lock() == nullptr || decks[(size_t) d].job != job)
                        return;
                    auto& state = decks[(size_t) d].state;
                    state.searching = false;
                    const auto& t = *decks[(size_t) d].track;
                    library.setFoundVideo (t.libraryId, found != juce::File());
                    const std::vector<SongVideo> videos = found == juce::File() ? std::vector<SongVideo>() : std::vector<SongVideo> { fitted (t.libraryId, t.file, SongVideo { found }) };
                    if (! sameSources (videos, state.videos) || state.origin == Origin::none)
                        scene.decks[(size_t) d].revision = nextRevision++;
                    state.videos = videos;
                    state.origin = videos.empty() ? Origin::none : Origin::automatic;
                    publish();
                });
            });
        }
    }
    if (deck.track != nullptr)
        for (auto& v : deck.state.videos) v = fitted (deck.track->libraryId, deck.track->file, v);
    auto& target = scene.decks[(size_t) d];
    if (target.track != deck.track || ! sameSources (previous.videos, deck.state.videos))
    {
        target.revision = nextRevision++;
        target.skip = 0;
    }
    publish();
}

void VideoManager::setOverride (int d, const juce::File& f)
{
    auto& deck = decks[(size_t) d];
    if (deck.track == nullptr)
        return report ("Deck " + deckLetter (d) + T8 (": Erst einen Track laden, dann ein Video daraufziehen."));
    if (f != juce::File() && ! isVisualFile (f))
        return report (T8 ("Kein unterstütztes Video oder Bild."));
    deck.override_ = f;
    resolve (d);
}

void VideoManager::nextVideo()
{
    const int d = engine.getStatus().songDeck;
    if (d < 0 || decks[(size_t) d].state.videos.size() < 2)
        return report (T8 ("Der laufende Song hat kein weiteres Video."));
    ++scene.decks[(size_t) d].skip;
    publish();
}

void VideoManager::addSongVideos (std::int64_t track, const juce::Array<juce::File>& files)
{
    auto videos = library.getVideos (track).value_or (std::vector<SongVideo>());
    int added = 0;
    for (auto& f : files)
        if (isVisualFile (f) && std::none_of (videos.begin(), videos.end(), [&f] (auto& v) { return v.file == f; }))
        {
            videos.push_back ({ f });
            ++added;
        }
    if (added == 0)
        return;
    library.setVideos (track, videos);
    if (auto* t = library.find (track))
        report (T8 ("Video zugeordnet: ") + t->stored.title);
}

//==============================================================================
void VideoManager::setFallback (const juce::File& f)     { scene.fallback = f; settings.set ("video.fallback", f.getFullPathName()); publish(); }
void VideoManager::setPreview (const juce::File& f)      { scene.preview = f; publish(); }
void VideoManager::setSize (int w, int h)                { scene.width = w; scene.height = h; settings.set ("video.width", w); settings.set ("video.height", h); publish(); }
void VideoManager::setShift (double ms)                  { scene.shiftMs = ms; settings.set ("video.shift", ms); publish(); }

//==============================================================================
void VideoManager::setMapping (const Mapping& m)
{
    const auto screens = [] (const Mapping& x) { std::vector<std::pair<juce::String, bool>> v; for (auto& s : x.screens) v.emplace_back (s.monitor, s.enabled); return v; };
    const bool moved = screens (m) != screens (mapping_);
    mapping_ = m;
    settings.set ("video.mapping", mapping_.toVar());
    publish();
    if (moved)
        outputSwitched (registry.get ("video.output").isOn());
}

void VideoManager::setMonitor (const juce::String& name, int output)
{
    auto m = mapping_;
    const auto before = getMonitor (output);
    for (int i = 0; i < (int) m.screens.size(); ++i)
        if (i != output && getMonitor (i) == name)
            m.screens[(size_t) i].monitor = before;
    m.screens[(size_t) output].monitor = name;
    m.screens[(size_t) output].mode = {};                   // gehört zum bisherigen Bildschirm
    setMapping (m);
}

juce::String VideoManager::getMonitor (int output) const
{
    if (output < 0 || output >= (int) mapping_.screens.size())
        return {};
    if (const auto& chosen = mapping_.screens[(size_t) output].monitor; chosen.isNotEmpty())
        return chosen;
    juce::StringArray taken;
    for (auto& s : mapping_.screens) taken.add (s.monitor);
    for (int i = 0; i < output; ++i) if (mapping_.screens[(size_t) i].monitor.isEmpty()) taken.add (getMonitor (i));
    juce::String name;
    for (auto& m : MonitorInfo::all())
        if (! m.primary && ! taken.contains (m.name) && (name.isEmpty() || m.bounds.getWidth() > m.bounds.getHeight()))
            name = m.name;
    return name;
}

juce::Point<int> VideoManager::getOutputSize (int output) const
{
    if (output >= 0 && output < (int) mapping_.screens.size())
        if (const auto& m = mapping_.screens[(size_t) output].mode; ! m.isDefault())
            return { m.width, m.height };
    const auto name = getMonitor (output);
    for (auto& m : MonitorInfo::all())
        if (m.name == name) return { m.bounds.getWidth(), m.bounds.getHeight() };
    return { 1920, 1080 };
}

bool VideoManager::usesMonitor (const juce::String& name) const
{
    for (int i = 0; i < (int) mapping_.screens.size(); ++i)
        if (mapping_.screens[(size_t) i].enabled && name.isNotEmpty() && getMonitor (i) == name)
            return true;
    return false;
}

juce::StringArray VideoManager::getPresetNames() const
{
    juce::StringArray names;
    for (auto& p : presets) names.add (p.first);
    return names;
}

bool VideoManager::isPresetModified() const
{
    for (auto& p : presets)
        if (p.first == preset) return ! (p.second == mapping_);
    return true;
}

void VideoManager::savePresets()
{
    juce::Array<juce::var> list;
    for (auto& [name, m] : presets)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", name);
        o->setProperty ("mapping", m.toVar());
        list.add (o);
    }
    settings.set ("video.mapping.presets", list);
    settings.set ("video.mapping.preset", preset);
    sendChangeMessage();
}

void VideoManager::savePreset (const juce::String& name)
{
    if (name.trim().isEmpty())
        return;
    preset = name.trim();
    const auto it = std::find_if (presets.begin(), presets.end(), [this] (auto& p) { return p.first == preset; });
    if (it != presets.end()) it->second = mapping_;
    else                     presets.emplace_back (preset, mapping_);
    savePresets();
}

void VideoManager::loadPreset (const juce::String& name)
{
    for (auto& p : presets)
        if (p.first == name)
        {
            preset = name;
            settings.set ("video.mapping.preset", name);
            return setMapping (Mapping (p.second));
        }
}

void VideoManager::deletePreset (const juce::String& name)
{
    std::erase_if (presets, [&name] (auto& p) { return p.first == name; });
    if (preset == name) preset.clear();
    savePresets();
}

void VideoManager::stepPreset (int by)
{
    const auto names = getPresetNames();
    if (names.isEmpty())
        return report ("Noch kein Mapping-Preset gespeichert.");
    const int at = names.indexOf (preset), n = names.size();
    loadPreset (names[at < 0 ? (by > 0 ? 0 : n - 1) : (at + by + n) % n]);
    report ("Mapping: " + preset);
}

void VideoManager::setVideoFolder (const juce::File& f)
{
    folder = f;
    settings.set ("video.folder", f.getFullPathName());
    rescanFolder();
}

void VideoManager::rescanFolder()
{
    const int job = ++scanJob;
    index = nullptr;
    scanning = folder != juce::File();
    matchAgain = true;
    if (scanning)
        pool.addJob ([this, weak = std::weak_ptr<bool> (alive), stopped = stop, job, dir = folder]
        {
            const auto found = std::make_shared<const std::map<juce::String, juce::File>> (indexFolder (dir, *stopped));
            juce::MessageManager::callAsync ([this, weak, job, found]
            {
                if (weak.lock() == nullptr || job != scanJob)
                    return;
                index = found;
                scanning = false;
                matchAgain = true;
                for (int d = 0; d < numDecks; ++d)
                    resolve (d);
            });
        });
    for (int d = 0; d < numDecks; ++d)
        resolve (d);
}

//==============================================================================
juce::Image VideoManager::getThumbnail (const juce::File& f)
{
    if (f == juce::File())
        return {};
    const auto path = f.getFullPathName();
    if (const auto it = thumbnails.find (path); it != thumbnails.end())
        return it->second;
    if (requested.insert (path).second)
        pool.addJob ([this, weak = std::weak_ptr<bool> (alive), f, path, dir = settings.getFile().getSiblingFile ("thumbs")]
        {
            const auto key = path.toLowerCase() + "|" + juce::String (f.getSize()) + "|" + juce::String (f.getLastModificationTime().toMilliseconds());
            const auto cached = dir.getChildFile (juce::String::toHexString (key.hashCode64()) + ".png");
            auto image = juce::ImageFileFormat::loadFrom (cached);
            if (! image.isValid() && f.existsAsFile())
            {
                image = makeThumbnail (f, 192, 108);
                if (image.isValid() && dir.createDirectory().wasOk())
                {
                    juce::FileOutputStream out (cached);
                    if (out.openedOk()) juce::PNGImageFormat().writeImageToStream (image, out);
                }
            }
            juce::MessageManager::callAsync ([this, weak, path, image]
            {
                if (weak.lock() == nullptr)
                    return;
                thumbnails[path] = image;
                if (! image.isValid()) broken.insert (path);
                sendChangeMessage();
            });
        });
    return {};
}

void VideoManager::publish()
{
    scene.clips = clips;
    scene.outputs.clear();
    for (int i = 0; i < (int) mapping_.screens.size(); ++i)
    {
        auto screen = mapping_.screens[(size_t) i];
        screen.monitor = getMonitor (i);
        const auto size = getOutputSize (i);
        // Zwei Ausgänge auf einem Bildschirm würden sich verdecken; der erste gewinnt.
        if (std::any_of (scene.outputs.begin(), scene.outputs.end(), [&screen] (auto& o) { return o.screen.enabled && o.screen.monitor == screen.monitor; })) screen.enabled = false;
        scene.outputs.push_back ({ std::move (screen), size.x, size.y });
    }
    scene.titleLook = nowPlaying.getLook();
    scene.titleText = nowPlaying.getText();
    scene.titleRevision = nowPlaying.getTextRevision();
    for (int d = 0; d < numDecks; ++d)
    {
        scene.decks[(size_t) d].track = decks[(size_t) d].track;
        scene.decks[(size_t) d].videos = decks[(size_t) d].state.videos;
    }
    auto copy = std::make_shared<VideoScene> (scene);
    copy->titleText.cover = scene.titleText.cover.createCopy();        // Bilder nie zwischen Threads teilen
    engine.setScene (std::move (copy));
    sendChangeMessage();
}

void VideoManager::timerCallback()
{
    for (int d = 0; d < numDecks; ++d)
    {
        auto& deck = decks[(size_t) d];
        if (const auto t = loader.getTrack (d); t != deck.track)
        {
            deck.track = t;
            deck.override_ = juce::File();
            deck.state = {};
            resolve (d);
        }
        else if (t != nullptr && deck.libraryRevision != library.getVideoRevision())
            resolve (d);
    }
    if (! matching && ! scanning && ! library.isImporting() && (matchAgain || matchedTracks != library.size()))
        findMatches();
    if (scene.titleRevision != nowPlaying.getTextRevision() || ! (scene.titleLook == nowPlaying.getLook()))
        publish();
    engine.shownDeck = nowPlaying.getShownDeck();
    engine.audioLatencyMs = getAudioLatencyMs != nullptr ? getAudioLatencyMs() : 0.0;
}
}
