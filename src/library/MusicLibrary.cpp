#include "MusicLibrary.h"
#include "audio/AudioDecoder.h"
#include "audio/TrackLoader.h"
#include "core/ControlCatalog.h"
#include "core/Musical.h"
#include "core/Text.h"
#include <condition_variable>
#include <future>
#include <thread>
#include <windows.h>

namespace dj
{
/** Schnitte als "song:video;song:video" in Sekunden. */
static juce::String textOf (const std::vector<SongVideo::Cut>& cuts)
{
    juce::StringArray parts;
    for (auto& c : cuts) parts.add (juce::String (c.song, 3) + ":" + juce::String (c.video, 3));
    return parts.joinIntoString (";");
}

static std::vector<SongVideo::Cut> cutsFrom (const juce::String& text)
{
    std::vector<SongVideo::Cut> cuts;
    for (auto& part : juce::StringArray::fromTokens (text, ";", {}))
        if (part.containsChar (':')) cuts.push_back ({ part.upToFirstOccurrenceOf (":", false, false).getDoubleValue(), part.fromFirstOccurrenceOf (":", false, false).getDoubleValue() });
    std::sort (cuts.begin(), cuts.end(), [] (auto& a, auto& b) { return a.song < b.song; });
    return cuts;
}

static const char* const columnsSql =
    "SELECT t.id, t.path, t.title, t.artist, t.album, t.genre, t.comment, t.tags, t.duration, t.bpm, t.first_beat, t.music_key, "
    "t.cue, t.hot_cues, t.favorite, t.play_count, t.added_at, t.missing, t.analyzed, t.last_played FROM tracks t ";

juce::String MusicLibrary::cuesToText (const std::array<double, 8>& cues)
{
    juce::StringArray parts;
    for (auto c : cues) parts.add (c < 0.0 ? "-1" : juce::String (c, 9));
    return parts.joinIntoString (",");
}

//==============================================================================
MusicLibrary::Worker::Worker (const juce::String& name, Priority p) : Thread (name) { startThread (p); }
MusicLibrary::Worker::~Worker() { stop(); }
void MusicLibrary::Worker::stop() { signalThreadShouldExit(); notify(); stopThread (30000); }

void MusicLibrary::Worker::add (std::function<void()> f)
{
    { const juce::ScopedLock sl (lock); jobs.push_back (std::move (f)); }
    notify();
}

void MusicLibrary::Worker::run()
{
    const MediaFoundationScope com;
    while (! threadShouldExit())
    {
        std::function<void()> job;
        {
            const juce::ScopedLock sl (lock);
            if (! jobs.empty()) { job = std::move (jobs.front()); jobs.pop_front(); }
        }
        if (job == nullptr) { wait (-1); continue; }
        try { job(); }
        catch (const std::exception& e) { juce::Logger::writeToLog (juce::String ("Bibliothek: ") + e.what()); }
    }
}

//==============================================================================
MusicLibrary::MusicLibrary (const juce::File& f)
    : databaseFile (f), database (f), files ("Djing Bibliothek", juce::Thread::Priority::low),
      covers ("Djing Cover", juce::Thread::Priority::low)
{
    for (int i = 0; i < juce::jlimit (1, 4, juce::SystemStats::getNumCpus() / 4); ++i)
        analysis.push_back (std::make_unique<Worker> ("Djing Analyse " + juce::String (i + 1), juce::Thread::Priority::background));
    const auto oldest = juce::Time::currentTimeMillis() - (std::int64_t) historyDays * 24 * 3600 * 1000;
    DatabaseManager::Statement (database, "DELETE FROM history WHERE session_id IN (SELECT id FROM sessions WHERE started_at < ?)").bind (oldest).run();
    DatabaseManager::Statement (database, "DELETE FROM sessions WHERE started_at < ?").bind (oldest).run();
    load();
    loadFolders();
}

MusicLibrary::~MusicLibrary()
{
    alive.reset();
    stopAll = true;
    covers.stop();
    analysis.clear();
    files.stop();
}

void MusicLibrary::post (std::function<void()> f)
{
    juce::MessageManager::callAsync ([weak = std::weak_ptr<bool> (alive), f = std::move (f)] { if (weak.lock() != nullptr) f(); });
}

void MusicLibrary::report (const juce::String& m) { if (onMessage) onMessage (m); }

LibraryTrack MusicLibrary::readRow (DatabaseManager::Statement& s) const
{
    LibraryTrack t;
    t.stored.id = s.getInt (0);
    t.path = s.getText (1);
    t.stored.title = s.getText (2);
    t.stored.artist = s.getText (3);
    t.album = s.getText (4);
    t.genre = s.getText (5);
    t.comment = s.getText (6);
    t.tags = s.getText (7);
    t.duration = s.getDouble (8);
    t.stored.bpm = s.getDouble (9);
    t.stored.firstBeat = s.getDouble (10);
    t.stored.key = (int) s.getInt (11);
    t.stored.cue = s.getDouble (12);
    const auto cues = juce::StringArray::fromTokens (s.getText (13), ",", {});
    for (int i = 0; i < juce::jmin (8, cues.size()); ++i)
        t.stored.hotCues[(size_t) i] = cues[i].getDoubleValue();
    t.favorite = s.getInt (14) != 0;
    t.playCount = (int) s.getInt (15);
    t.addedAt = s.getInt (16);
    t.missing = s.getInt (17) != 0;
    t.analyzed = s.getInt (18) != 0;
    t.lastPlayed = s.getInt (19);
    t.searchText = (t.stored.title + " " + t.stored.artist + " " + t.album + " " + t.genre + " " + t.tags + " " + t.comment + " "
                    + keyText (t.stored.key) + " " + juce::String (juce::roundToInt (t.stored.bpm)) + " " + t.file().getFileName()).toLowerCase();
    return t;
}

void MusicLibrary::load()
{
    tracks.clear();
    indexOf.clear();
    DatabaseManager::Statement s (database, columnsSql);
    while (s.step())
    {
        tracks.push_back (readRow (s));
        indexOf[tracks.back().stored.id] = tracks.size() - 1;
    }
    playlists.clear();
    DatabaseManager::Statement p (database, "SELECT id, name FROM playlists ORDER BY name COLLATE NOCASE");
    while (p.step())
        playlists.push_back ({ p.getInt (0), p.getText (1) });
    songVideos.clear();
    DatabaseManager::Statement v (database, "SELECT track_id, path, song_offset, video_start, video_end, looped, speed, cuts, fit FROM track_videos ORDER BY id");
    while (v.step())
    {
        auto& list = songVideos[v.getInt (0)];
        if (const auto path = v.getText (1); path.isNotEmpty())
            list.push_back ({ juce::File (path), v.getDouble (2), v.getDouble (3), v.getDouble (4), v.getInt (5) != 0,
                              juce::jlimit (0.5, 2.0, v.getDouble (6)), cutsFrom (v.getText (7)), v.getInt (8) == (int) SongVideo::Fit::manual ? SongVideo::Fit::manual : SongVideo::Fit::open });
    }
    songLights.clear();
    DatabaseManager::Statement l (database, "SELECT track_id, song_offset, executor, cue FROM track_lights ORDER BY song_offset, id");
    while (l.step())
        songLights[l.getInt (0)].push_back ({ l.getDouble (1), juce::jlimit (0, numLightExecutors - 1, (int) l.getInt (2)), (int) l.getInt (3) });
    loadSessions();
    sendChangeMessage();
}

static juce::String stampOf (const juce::File& f) { return juce::String (f.getSize()) + "|" + juce::String (f.getLastModificationTime().toMilliseconds()); }

std::optional<SongVideo> MusicLibrary::getVideoFit (std::int64_t id, const juce::File& video) const
{
    DatabaseManager::Statement s (const_cast<DatabaseManager&> (database), "SELECT song_offset, speed, cuts, fit FROM video_fits WHERE track_id = ? AND path = ? AND stamp = ?");
    s.bind (id).bind (video.getFullPathName()).bind (stampOf (video));
    if (! s.step()) return {};
    SongVideo v { video, s.getDouble (0) };
    v.speed = juce::jlimit (0.5, 2.0, s.getDouble (1));
    v.cuts = cutsFrom (s.getText (2));
    v.fit = s.getInt (3) == (int) SongVideo::Fit::automatic ? SongVideo::Fit::automatic : SongVideo::Fit::none;
    return v;
}

void MusicLibrary::setVideoFit (std::int64_t id, const SongVideo& v)
{
    if (find (id) == nullptr) return;
    DatabaseManager::Statement (database, "INSERT OR REPLACE INTO video_fits (track_id, path, stamp, song_offset, speed, cuts, fit) VALUES (?, ?, ?, ?, ?, ?, ?)")
        .bind (id).bind (v.file.getFullPathName()).bind (stampOf (v.file)).bind (v.offset).bind (v.speed).bind (textOf (v.cuts)).bind ((int) v.fit).run();
}

std::optional<std::vector<SongVideo>> MusicLibrary::getVideos (std::int64_t id) const
{
    const auto it = songVideos.find (id);
    return it != songVideos.end() ? std::optional (it->second) : std::nullopt;
}

void MusicLibrary::setVideos (std::int64_t id, const std::optional<std::vector<SongVideo>>& videos)
{
    if (find (id) == nullptr)
        return;
    {
        DatabaseManager::Transaction t (database);
        DatabaseManager::Statement (database, "DELETE FROM track_videos WHERE track_id = ?").bind (id).run();
        DatabaseManager::Statement s (database, "INSERT INTO track_videos (track_id, path, song_offset, video_start, video_end, looped, speed, cuts, fit) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)");
        if (videos.has_value() && videos->empty())
            s.bind (id).bind (juce::String()).bind (0.0).bind (0.0).bind (0.0).bind (true).bind (1.0).bind (juce::String()).bind (0).run();
        else if (videos.has_value())
            for (auto& v : *videos)
                s.bind (id).bind (v.file.getFullPathName()).bind (v.offset).bind (v.start).bind (v.end).bind (v.loop).bind (v.speed).bind (textOf (v.cuts)).bind ((int) v.fit).run();
    }
    if (videos.has_value()) songVideos[id] = *videos;
    else                    songVideos.erase (id);
    ++videoRevision;
    sendChangeMessage();
}

void MusicLibrary::setFoundVideo (std::int64_t id, bool found)
{
    if (id != 0 && (found ? foundVideos.insert (id).second : foundVideos.erase (id) > 0))
        sendChangeMessage();
}

MusicLibrary::VideoCount MusicLibrary::countVideos (std::int64_t id) const
{
    if (const auto it = songVideos.find (id); it != songVideos.end())
        return { (int) it->second.size(), false };
    return foundVideos.contains (id) ? VideoCount { 1, true } : VideoCount {};
}

std::vector<SongLight> MusicLibrary::getLights (std::int64_t id) const
{
    const auto it = songLights.find (id);
    return it != songLights.end() ? it->second : std::vector<SongLight>();
}

void MusicLibrary::setLights (std::int64_t id, std::vector<SongLight> list)
{
    if (find (id) == nullptr)
        return;
    std::stable_sort (list.begin(), list.end(), [] (auto& a, auto& b) { return a.offset < b.offset; });
    {
        DatabaseManager::Transaction t (database);
        DatabaseManager::Statement (database, "DELETE FROM track_lights WHERE track_id = ?").bind (id).run();
        DatabaseManager::Statement s (database, "INSERT INTO track_lights (track_id, song_offset, executor, cue) VALUES (?, ?, ?, ?)");
        for (auto& x : list) s.bind (id).bind (x.offset).bind (x.executor).bind (x.cue).run();
    }
    if (list.empty()) songLights.erase (id);
    else              songLights[id] = std::move (list);
    sendChangeMessage();
}

void MusicLibrary::reload (std::int64_t id)
{
    DatabaseManager::Statement s (database, (juce::String (columnsSql) + "WHERE t.id = ?").toRawUTF8());
    s.bind (id);
    if (! s.step())
        return;
    if (const auto it = indexOf.find (id); it != indexOf.end())
    {
        tracks[it->second] = readRow (s);
    }
    else
    {
        tracks.push_back (readRow (s));
        indexOf[id] = tracks.size() - 1;
    }
    sendChangeMessage();
}

const LibraryTrack* MusicLibrary::find (std::int64_t id) const
{
    const auto it = indexOf.find (id);
    return it != indexOf.end() ? &tracks[it->second] : nullptr;
}

std::vector<std::int64_t> MusicLibrary::query (View view, std::int64_t listId, const juce::String& search, Column sortBy, bool ascending) const
{
    auto& db = const_cast<DatabaseManager&> (database);
    std::vector<const LibraryTrack*> rows;
    if (view == View::history || view == View::playlist)
    {
        DatabaseManager::Statement s (db, view == View::history ? (listId == 0 ? "SELECT track_id FROM history GROUP BY track_id ORDER BY MAX(id) DESC"
                                                                                                 : "SELECT track_id FROM history WHERE session_id = ? ORDER BY played_at, id")
                                                                : "SELECT track_id FROM playlist_tracks WHERE playlist_id = ? ORDER BY id");
        if (listId != 0)
            s.bind (listId);
        while (s.step())
            if (auto* t = find (s.getInt (0)))
                rows.push_back (t);
    }
    else
    {
        for (auto& t : tracks)
            if (view == View::all || (view == View::favorites && t.favorite) || (view == View::missing && t.missing))
                rows.push_back (&t);
    }

    for (auto& word : juce::StringArray::fromTokens (search.toLowerCase(), " ", "\""))
        if (word.isNotEmpty())
            std::erase_if (rows, [&] (auto* t) { return ! t->searchText.contains (word); });

    // Historie bleibt zeitlich sortiert, bis eine Spalte gewählt wird (Column 0). "Zuletzt" meint dort die Uhrzeit an diesem Abend.
    if ((view == View::history && listId != 0 && sortBy == Column::lastPlayed) || sortBy == Column::position)
    {
        if (! ascending) std::reverse (rows.begin(), rows.end());
    }
    else if ((int) sortBy != 0)
    {
        const auto videoCount = [this] (const LibraryTrack& t) { const auto v = countVideos (t.stored.id); return v.automatic ? 1 : v.count * 2; };
        const auto compare = [this, sortBy, &videoCount] (const LibraryTrack& a, const LibraryTrack& b) -> int
        {
            const auto number = [] (auto x, auto y) { return x < y ? -1 : (x > y ? 1 : 0); };
            const auto camelot = [] (int k) { const auto t = keyText (k); return k < 0 ? 1000 : t.getIntValue() * 2 + (t.containsChar ('B') && t.indexOfChar ('B') < 3 ? 1 : 0); };
            switch (sortBy)
            {
                case Column::favorite: return number (b.favorite, a.favorite);
                case Column::title:    return a.stored.title.compareNatural (b.stored.title);
                case Column::artist:   return a.stored.artist.compareNatural (b.stored.artist);
                case Column::album:    return a.album.compareNatural (b.album);
                case Column::genre:    return a.genre.compareNatural (b.genre);
                case Column::bpm:      return number (a.stored.bpm, b.stored.bpm);
                case Column::key:      return number (camelot (a.stored.key), camelot (b.stored.key));
                case Column::duration: return number (a.duration, b.duration);
                case Column::tags:     return a.tags.compareNatural (b.tags);
                case Column::comment:  return a.comment.compareNatural (b.comment);
                case Column::position: break;
                case Column::tonight:  return number (playedTonight (b.stored.id), playedTonight (a.stored.id));
                case Column::plays:    return number (a.playCount, b.playCount);
                case Column::added:    return number (a.addedAt, b.addedAt);
                case Column::video:    return number (videoCount (b), videoCount (a));
                case Column::lastPlayed: return number (a.lastPlayed, b.lastPlayed);
            }
            return 0;
        };
        std::stable_sort (rows.begin(), rows.end(), [&] (auto* a, auto* b) { return ascending ? compare (*a, *b) < 0 : compare (*b, *a) < 0; });
    }

    std::vector<std::int64_t> ids;
    ids.reserve (rows.size());
    for (auto* t : rows) ids.push_back (t->stored.id);
    return ids;
}

//==============================================================================
juce::String MusicLibrary::fingerprint (const juce::File& f)
{
    // Größe und 64 KB aus der Mitte: erkennt verschobene und umbenannte Dateien, ohne sie ganz zu lesen.
    juce::FileInputStream in (f);
    if (! in.openedOk())
        return {};
    std::uint64_t hash = 14695981039346656037ull;
    const auto add = [&hash] (std::uint8_t b) { hash = (hash ^ b) * 1099511628211ull; };
    const auto size = in.getTotalLength();
    for (int i = 0; i < 8; ++i) add ((std::uint8_t) (size >> (i * 8)));
    juce::HeapBlock<std::uint8_t> data (65536);
    in.setPosition (juce::jmax ((juce::int64) 0, size / 2 - 32768));
    const int n = in.read (data, 65536);
    for (int i = 0; i < n; ++i) add (data[i]);
    return juce::String::toHexString ((juce::int64) hash);
}

juce::String MusicLibrary::CheckResult::text() const
{
    juce::StringArray parts;
    const auto add = [&parts] (int n, const char* what) { if (n > 0) parts.add (juce::String (n) + " " + T8 (what)); };
    add (added, "neu");
    add (changed, "geändert");
    add (moved, "verschoben");
    add (restored, "wieder da");
    add (missing, "fehlen");
    add (failed, "nicht lesbar");
    add (cloud, "nur in der Cloud (übersprungen)");
    return parts.isEmpty() ? T8 ("keine Änderungen") : parts.joinIntoString (", ");
}

MusicLibrary::KnownFiles MusicLibrary::loadKnown()
{
    KnownFiles known;
    DatabaseManager::Statement s (database, "SELECT path, id, file_size, file_time, missing FROM tracks");
    while (s.step())
        known[s.getText (0).toLowerCase()] = { s.getInt (1), s.getInt (2), s.getInt (3), s.getInt (4) != 0, false };
    return known;
}

/** Vergleicht nur Verzeichnisdaten mit der Datenbank. Was sich unterscheidet, landet in candidates. */
void MusicLibrary::compare (const std::vector<FileEntry>& entries, KnownFiles& known, std::vector<Candidate>& candidates, std::vector<std::int64_t>& touched, CheckResult& result)
{
    std::vector<std::pair<std::int64_t, const FileEntry*>> baseline;
    std::vector<std::int64_t> restored;
    for (auto& e : entries)
    {
        ++result.files;
        const auto [it, isNew] = known.try_emplace (e.path.toLowerCase(), Known { 0, e.size, e.time, false, true });
        auto& k = it->second;
        if (isNew)
        {
            if (e.cloudOnly) ++result.cloud;
            else             candidates.push_back ({ e, 0 });
            continue;
        }
        k.seen = true;
        if (k.id == 0)
            continue;                                       // in dieser Liste doppelt
        if (std::exchange (k.missing, false))
            restored.push_back (k.id);
        if (k.size < 0)
            baseline.emplace_back (k.id, &e);
        else if (! e.sameAs (k.size, k.time) && ! e.cloudOnly)
            candidates.push_back ({ e, k.id });
    }
    result.restored += (int) restored.size();
    touched.insert (touched.end(), restored.begin(), restored.end());

    // Kleine Portionen: Während einer Transaktion wartet auch das Laden auf ein Deck.
    for (size_t i = 0; i < baseline.size() && ! stopAll;)
    {
        DatabaseManager::Transaction t (database);
        DatabaseManager::Statement s (database, "UPDATE tracks SET file_size = ?, file_time = ? WHERE id = ?");
        for (const auto end = juce::jmin (i + 1000, baseline.size()); i < end; ++i)
            s.bind (baseline[i].second->size).bind (baseline[i].second->time).bind (baseline[i].first).run();
    }
    for (size_t i = 0; i < restored.size() && ! stopAll;)
    {
        DatabaseManager::Transaction t (database);
        DatabaseManager::Statement s (database, "UPDATE tracks SET missing = 0 WHERE id = ?");
        for (const auto end = juce::jmin (i + 1000, restored.size()); i < end; ++i)
            s.bind (restored[i]).run();
    }
}

MusicLibrary::Prepared MusicLibrary::prepare (Candidate c)
{
    const juce::File file (c.entry.path);
    Prepared p { std::move (c), fingerprint (file), {} };
    if (p.print.isNotEmpty())
        p.meta = Metadata::read (file);
    return p;
}

MusicLibrary::Stored MusicLibrary::store (const Prepared& p, std::int64_t& id)
{
    const auto& e = p.candidate.entry;
    id = p.candidate.id;
    if (p.print.isEmpty())
        return Stored::failed;
    const auto& m = p.meta;
    if (id != 0)
    {
        // Tags geändert: Titel und Co. übernehmen. Grid, Cues, Notizen und Favoriten bleiben immer erhalten.
        DatabaseManager::Statement (database, "UPDATE tracks SET title = ?, artist = ?, album = ?, genre = ?, fingerprint = ?, file_size = ?, file_time = ?, "
                                              "analyzed = CASE WHEN ABS(duration - ?8) > 2 THEN 0 ELSE analyzed END, duration = CASE WHEN ABS(duration - ?8) > 2 THEN ?8 ELSE duration END WHERE id = ?9")
            .bind (m.title).bind (m.artist).bind (m.album).bind (m.genre).bind (p.print).bind (e.size).bind (e.time).bind (m.duration).bind (id).run();
        return Stored::changed;
    }
    {
        DatabaseManager::Statement s (database, "SELECT id FROM tracks WHERE path = ?");
        s.bind (e.path);
        if (s.step())
        {
            id = s.getInt (0);
            return Stored::unchanged;                       // kam inzwischen auf anderem Weg herein
        }
    }
    {
        DatabaseManager::Statement s (database, "SELECT id, path FROM tracks WHERE fingerprint = ?");
        s.bind (p.print);
        while (s.step())
            if (! juce::File (s.getText (1)).existsAsFile())
            {
                id = s.getInt (0);
                DatabaseManager::Statement (database, "UPDATE tracks SET path = ?, missing = 0, file_size = ?, file_time = ? WHERE id = ?").bind (e.path).bind (e.size).bind (e.time).bind (id).run();
                return Stored::moved;
            }
    }
    DatabaseManager::Statement (database, "INSERT INTO tracks (path, fingerprint, title, artist, album, genre, duration, added_at, file_size, file_time) VALUES (?,?,?,?,?,?,?,?,?,?)")
        .bind (e.path).bind (p.print).bind (m.title).bind (m.artist).bind (m.album).bind (m.genre).bind (m.duration)
        .bind ((std::int64_t) juce::Time::currentTimeMillis()).bind (e.size).bind (e.time).run();
    id = database.lastInsertId();
    return Stored::added;
}

/** Liest Tags mit mehreren Threads und schreibt die Ergebnisse gebündelt. */
void MusicLibrary::readFiles (const std::vector<Candidate>& candidates, CheckResult& result)
{
    if (candidates.empty())
        return;
    importDone = 0;
    importTotal = (int) candidates.size();
    reading = true;
    post ([this] { sendChangeMessage(); });

    std::mutex mutex;
    std::condition_variable ready;
    std::vector<Prepared> finished;
    std::atomic<size_t> next { 0 };
    std::vector<std::thread> readers;
    for (size_t i = 0; i < juce::jmin ((size_t) 4, candidates.size()); ++i)
        readers.emplace_back ([&]
        {
            SetThreadPriority (GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            const MediaFoundationScope com;
            for (size_t n; ! stopAll && (n = next.fetch_add (1)) < candidates.size();)
            {
                Prepared p { candidates[n], {}, {} };
                try { p = prepare (candidates[n]); }
                catch (const std::exception& e) { juce::Logger::writeToLog (candidates[n].entry.path + ": " + e.what()); }
                { const std::scoped_lock sl (mutex); finished.push_back (std::move (p)); }
                ready.notify_one();
            }
        });

    size_t done = 0;
    std::vector<Prepared> batch;
    while (done < candidates.size() && ! stopAll)
    {
        {
            std::unique_lock ul (mutex);
            ready.wait_for (ul, std::chrono::milliseconds (100), [&] { return ! finished.empty(); });
            batch.swap (finished);
        }
        if (batch.empty())
            continue;
        std::vector<std::int64_t> ids;
        try
        {
            DatabaseManager::Transaction t (database);
            for (auto& p : batch)
            {
                std::int64_t id = 0;
                switch (store (p, id))
                {
                    case Stored::added:     ++result.added; break;
                    case Stored::moved:     ++result.moved; break;
                    case Stored::changed:   ++result.changed; break;
                    case Stored::failed:    ++result.failed; juce::Logger::writeToLog ("Nicht lesbar: " + p.candidate.entry.path); continue;
                    case Stored::unchanged: continue;
                }
                ids.push_back (id);
            }
        }
        catch (const std::exception& e)
        {
            result.failed += (int) batch.size();
            ids.clear();
            juce::Logger::writeToLog (juce::String ("Bibliothek: ") + e.what());
        }
        done += batch.size();
        batch.clear();
        importDone = (int) done;
        post ([this, ids] { refreshTracks (ids); });
        juce::Thread::sleep (20);                           // sammelt die nächste Portion
    }
    for (auto& r : readers)
        r.join();
    reading = false;
}

void MusicLibrary::refreshTracks (const std::vector<std::int64_t>& ids)
{
    if (ids.size() > 500)
        load();
    else
        for (auto id : ids) reload (id);
    for (auto id : ids)
        if (auto* t = find (id); t != nullptr && ! t->analyzed && ! t->missing)
            queueAnalysis (id);
    sendChangeMessage();
}

std::int64_t MusicLibrary::importNow (const juce::File& file)
{
    if (! file.existsAsFile() || ! AudioDecoder::isSupported (file))
        return 0;
    try
    {
        std::int64_t id = 0;
        {
            DatabaseManager::Statement s (database, "SELECT id, missing FROM tracks WHERE path = ?");
            s.bind (file.getFullPathName());
            if (s.step())
            {
                id = s.getInt (0);
                if (s.getInt (1) == 0)
                    return id;
            }
        }
        if (id != 0)
            DatabaseManager::Statement (database, "UPDATE tracks SET missing = 0 WHERE id = ?").bind (id).run();
        else
        {
            DatabaseManager::Statement (database, "DELETE FROM ignored WHERE path = ?").bind (file.getFullPathName()).run();
            store (prepare ({ FileEntry::of (file), 0 }), id);
        }
        if (id != 0)
            reload (id);
        return id;
    }
    catch (const std::exception& e) { report (e.what()); return 0; }
}

void MusicLibrary::import (const juce::Array<juce::File>& sources)
{
    ++openImports;
    sendChangeMessage();
    files.add ([this, sources]
    {
        const juce::ScopeGuard finished { [this] { --openImports; post ([this] { sendChangeMessage(); }); } };
        CheckResult result;
        std::vector<FileEntry> entries;
        for (auto& source : sources)
        {
            if (source.isDirectory())                    scanFolder (source.getFullPathName(), stopAll, entries);
            else if (AudioDecoder::isSupported (source)) entries.push_back (FileEntry::of (source));
        }
        auto known = loadKnown();
        std::vector<Candidate> candidates;
        std::vector<std::int64_t> touched;
        compare (entries, known, candidates, touched, result);
        {
            DatabaseManager::Transaction t (database);
            DatabaseManager::Statement s (database, "DELETE FROM ignored WHERE path = ?");
            for (auto& c : candidates) s.bind (c.entry.path).run();
        }
        post ([this, touched] { refreshTracks (touched); });
        readFiles (candidates, result);
        post ([this, result] { loadFolders(); report ("Import: " + result.text()); sendChangeMessage(); });
    });
}

//==============================================================================
static bool isInside (const juce::String& path, const juce::String& folder) { return path.startsWithIgnoreCase (folder.trimCharactersAtEnd ("\\") + "\\"); }

void MusicLibrary::loadFolders()
{
    std::map<std::int64_t, bool> available;
    for (auto& f : folders) available[f.id] = f.available;
    folders.clear();
    {
        DatabaseManager::Statement s (database, "SELECT id, path FROM folders ORDER BY path COLLATE NOCASE");
        while (s.step())
            folders.push_back ({ s.getInt (0), s.getText (1) });
    }
    for (auto& f : folders)
    {
        if (const auto it = available.find (f.id); it != available.end())
            f.available = it->second;
        for (auto& t : tracks)
            f.tracks += ! t.missing && isInside (t.path, f.path) ? 1 : 0;
    }
    sendChangeMessage();
}

juce::Result MusicLibrary::addFolder (const juce::File& f)
{
    const auto path = f.getFullPathName();
    if (! f.isDirectory())
        return juce::Result::fail (T8 ("Ordner nicht gefunden: ") + path);
    for (auto& other : folders)
        if (path.equalsIgnoreCase (other.path) || isInside (path, other.path))
            return juce::Result::fail (T8 ("Dieser Ordner wird bereits überwacht: ") + other.path);
    {
        DatabaseManager::Transaction t (database);
        for (auto& other : folders)
            if (isInside (other.path, path))                // geht im neuen Ordner auf
                DatabaseManager::Statement (database, "DELETE FROM folders WHERE id = ?").bind (other.id).run();
        DatabaseManager::Statement (database, "INSERT INTO folders (path) VALUES (?)").bind (path).run();
    }
    loadFolders();
    checkFolders();
    return juce::Result::ok();
}

void MusicLibrary::removeFolder (std::int64_t id)
{
    DatabaseManager::Statement (database, "DELETE FROM folders WHERE id = ?").bind (id).run();
    loadFolders();
}

void MusicLibrary::searchMissingIn (const juce::File& folder)
{
    files.add ([this, folder]
    {
        std::unordered_map<juce::String, std::int64_t> wanted;
        {
            DatabaseManager::Statement s (database, "SELECT fingerprint, id FROM tracks WHERE missing = 1");
            while (s.step()) wanted[s.getText (0)] = s.getInt (1);
        }
        std::vector<std::int64_t> found;
        for (const auto& entry : juce::RangedDirectoryIterator (folder, true, "*", juce::File::findFiles))
        {
            if (files.stopping()) return;
            if (wanted.empty()) break;
            const auto f = entry.getFile();
            if (! AudioDecoder::isSupported (f)) continue;
            if (const auto it = wanted.find (fingerprint (f)); it != wanted.end())
            {
                DatabaseManager::Statement (database, "UPDATE OR IGNORE tracks SET path = ?, missing = 0, file_size = -1 WHERE id = ?").bind (f.getFullPathName()).bind (it->second).run();
                found.push_back (it->second);
                wanted.erase (it);
            }
        }
        post ([this, found, open = wanted.size()]
        {
            for (auto id : found) reload (id);
            report (juce::String (found.size()) + T8 (" verschobene Dateien gefunden, ") + juce::String (open) + " fehlen noch");
        });
    });
}

void MusicLibrary::startBackgroundWork()
{
    for (auto& t : tracks)
        if (! t.analyzed && ! t.missing)
            queueAnalysis (t.stored.id);
    ++openChecks;
    files.add ([this]
    {
        check (true);
        const auto backup = databaseFile.getSiblingFile (databaseFile.getFileName() + ".bak");
        bool any = false;
        {
            DatabaseManager::Statement s (database, "SELECT 1 FROM tracks LIMIT 1");
            any = s.step();
        }
        if (any && ! stopAll && (! backup.existsAsFile() || juce::Time::getCurrentTime() - backup.getLastModificationTime() > juce::RelativeTime::days (1.0)))
            database.backupTo (backup);
    });
}

void MusicLibrary::checkFolders()
{
    ++openChecks;
    sendChangeMessage();
    files.add ([this] { check (false); });
}

void MusicLibrary::check (bool atStart)
{
    struct Scan { std::int64_t id = 0; juce::String path; bool available = false; std::vector<FileEntry> entries; };
    const juce::ScopeGuard finished { [this] { --openChecks; post ([this] { sendChangeMessage(); }); } };
    const double start = juce::Time::getMillisecondCounterHiRes();
    CheckResult result;

    std::vector<Scan> scans;
    std::unordered_set<juce::String> ignored;
    {
        DatabaseManager::Statement s (database, "SELECT id, path FROM folders");
        while (s.step()) scans.push_back ({ s.getInt (0), s.getText (1), false, {} });
        DatabaseManager::Statement i (database, "SELECT path FROM ignored");
        while (i.step()) ignored.insert (i.getText (0).toLowerCase());
    }

    // Ordner liegen oft auf verschiedenen Platten; ein schlafendes Laufwerk soll die anderen nicht aufhalten.
    {
        std::vector<std::future<void>> jobs;
        for (auto& s : scans)
            jobs.push_back (std::async (std::launch::async, [this, &s] { s.available = scanFolder (s.path, stopAll, s.entries); }));
    }
    if (stopAll)
        return;

    auto known = loadKnown();
    std::vector<Candidate> candidates;
    std::vector<std::int64_t> touched;
    for (auto& s : scans)
    {
        if (! ignored.empty())
            std::erase_if (s.entries, [&] (auto& e) { return ignored.contains (e.path.toLowerCase()) && ! known.contains (e.path.toLowerCase()); });
        compare (s.entries, known, candidates, touched, result);
    }

    // Alles, was in keinem Ordner auftauchte: einzeln nachsehen, auf nicht erreichbaren Laufwerken gar nicht erst.
    std::vector<std::pair<std::int64_t, bool>> missingChanged;
    std::unordered_map<juce::String, bool> roots;
    for (auto& [path, k] : known)
    {
        if (k.seen || k.id == 0)
            continue;
        if (stopAll)
            return;
        const auto root = path.substring (0, path.startsWith ("\\\\") ? juce::jmax (0, path.indexOfChar (path.indexOfChar (2, '\\') + 1, '\\')) : 3);    // C:\\ oder \\\\Server\\Freigabe
        const auto [it, isNew] = roots.try_emplace (root, false);
        if (isNew)
            it->second = juce::File (root).isDirectory();
        const bool missing = ! it->second || ! juce::File (path).existsAsFile();
        if (missing != k.missing)
        {
            missingChanged.emplace_back (k.id, missing);
            touched.push_back (k.id);
            ++(missing ? result.missing : result.restored);
        }
    }
    for (size_t i = 0; i < missingChanged.size() && ! stopAll;)
    {
        DatabaseManager::Transaction t (database);
        DatabaseManager::Statement s (database, "UPDATE tracks SET missing = ? WHERE id = ?");
        for (const auto end = juce::jmin (i + 1000, missingChanged.size()); i < end; ++i)
            s.bind (missingChanged[i].second).bind (missingChanged[i].first).run();
    }
    result.seconds = (juce::Time::getMillisecondCounterHiRes() - start) * 0.001;
    if (! touched.empty())
        post ([this, touched] { refreshTracks (touched); });

    readFiles (candidates, result);
    if (stopAll)
        return;
    result.missing = juce::jmax (0, result.missing - result.moved);     // Verschobene fehlen nicht mehr
    juce::Logger::writeToLog ("Musikordner: " + juce::String (result.files) + " Dateien in " + juce::String (result.seconds, 2) + T8 (" s geprüft, ") + result.text());

    std::unordered_map<std::int64_t, bool> available;
    for (auto& s : scans) available[s.id] = s.available;
    post ([this, result, available, atStart]
    {
        lastCheck = result;
        loadFolders();
        for (auto& f : folders)
            if (const auto it = available.find (f.id); it != available.end())
                f.available = it->second;
        const bool news = result.added + result.changed + result.moved + result.missing + result.restored + result.failed > 0;
        if (! folders.empty() && (news || ! atStart))
            report (T8 ("Musikordner geprüft: ") + result.text());
        sendChangeMessage();
    });
}

void MusicLibrary::queueAnalysis (std::int64_t id)
{
    const auto* t = find (id);
    if (t == nullptr || ! queued.insert (id).second)
        return;
    ++pendingAnalyses;
    analysis[nextAnalysis++ % analysis.size()]->add ([this, id, file = t->file()]
    {
        // Vielleicht lag der Track inzwischen auf einem Deck und ist fertig.
        bool needed = false;
        {
            DatabaseManager::Statement s (database, "SELECT analyzed FROM tracks WHERE id = ?");
            s.bind (id);
            needed = s.step() && s.getInt (0) == 0;
        }
        if (needed)
        {
            std::shared_ptr<Track> track;
            TrackLoader::decode (file, stopAll, [&] (auto t2) { track = t2; });
            if (stopAll)
                return;
            if (track != nullptr && track->isComplete())
                DatabaseManager::Statement (database, "UPDATE tracks SET analyzed = 1, duration = ?2, first_beat = CASE WHEN bpm > 0 THEN first_beat ELSE ?3 END, "
                                                      "bpm = CASE WHEN bpm > 0 THEN bpm ELSE ?4 END, music_key = CASE WHEN music_key >= 0 THEN music_key ELSE ?5 END WHERE id = ?1")
                    .bind (id).bind (track->lengthSeconds()).bind (track->meta.firstBeat.load()).bind (track->meta.bpm.load()).bind (track->meta.key.load()).run();
            else
                DatabaseManager::Statement (database, "UPDATE tracks SET analyzed = 1 WHERE id = ?").bind (id).run();   // unlesbar: nicht endlos wiederholen
        }
        --pendingAnalyses;
        post ([this, id] { queued.erase (id); reload (id); sendChangeMessage(); });
    });
}

void MusicLibrary::analyzeAgain (const std::vector<std::int64_t>& ids)
{
    for (auto id : ids)
    {
        DatabaseManager::Statement (database, "UPDATE tracks SET analyzed = 0, bpm = 0, first_beat = 0, music_key = -1 WHERE id = ?").bind (id).run();
        reload (id);
        queueAnalysis (id);
    }
}

//==============================================================================
void MusicLibrary::relocate (std::int64_t id, const juce::File& f)
{
    DatabaseManager::Statement (database, "UPDATE OR IGNORE tracks SET path = ?, fingerprint = ?, missing = 0, file_size = -1 WHERE id = ?").bind (f.getFullPathName()).bind (fingerprint (f)).bind (id).run();
    reload (id);
}

void MusicLibrary::remove (const std::vector<std::int64_t>& ids)
{
    {
        DatabaseManager::Transaction t (database);
        for (auto id : ids)
        {
            // Sonst käme der Track beim nächsten Abgleich seines Ordners zurück.
            DatabaseManager::Statement (database, "INSERT OR IGNORE INTO ignored (path) SELECT path FROM tracks WHERE id = ?").bind (id).run();
            DatabaseManager::Statement (database, "DELETE FROM tracks WHERE id = ?").bind (id).run();
        }
    }
    load();
}

void MusicLibrary::setFavorite (std::int64_t id, bool on)
{
    DatabaseManager::Statement (database, "UPDATE tracks SET favorite = ? WHERE id = ?").bind (on).bind (id).run();
    reload (id);
}

void MusicLibrary::writeTags (std::int64_t id, const tagfile::Changes& changes)
{
    const auto* t = find (id);
    if (t == nullptr)
        return;
    covers.add ([this, id, changes, file = t->file()]
    {
        // Stand der Datei statt der Bibliothek: Zwei schnelle Änderungen nacheinander dürfen sich nicht aufheben.
        auto wanted = Metadata::read (file);
        juce::String* const fields[] { &wanted.title, &wanted.artist, &wanted.album, &wanted.genre };
        for (size_t i = 0; i < changes.size(); ++i)
            if (changes[i].has_value()) *fields[i] = *changes[i];
        const auto result = Metadata::write (file, wanted);
        if (result.wasOk())
        {
            // Stand der Datei gleich mit übernehmen, sonst hielte der nächste Abgleich sie für geändert.
            auto same = id;
            store (prepare ({ FileEntry::of (file), id }), same);
        }
        post ([this, id, result, name = file.getFileName()]
        {
            if (result.failed())
                return report (T8 ("Tags nicht geändert: ") + result.getErrorMessage() + " (" + name + ")");
            reload (id);
            if (const auto* changed = find (id); changed != nullptr && onTagsWritten) onTagsWritten (*changed);
            report ("Tags gespeichert: " + name);
        });
    });
}

void MusicLibrary::setNotes (std::int64_t id, const juce::String& comment, const juce::String& tags)
{
    DatabaseManager::Statement (database, "UPDATE tracks SET comment = ?, tags = ? WHERE id = ?").bind (comment).bind (tags).bind (id).run();
    reload (id);
}

std::int64_t MusicLibrary::createPlaylist (const juce::String& name)
{
    DatabaseManager::Statement (database, "INSERT INTO playlists (name) VALUES (?)").bind (name).run();
    const auto id = database.lastInsertId();
    load();
    return id;
}

void MusicLibrary::renamePlaylist (std::int64_t id, const juce::String& name)
{
    DatabaseManager::Statement (database, "UPDATE playlists SET name = ? WHERE id = ?").bind (name).bind (id).run();
    load();
}

void MusicLibrary::deletePlaylist (std::int64_t id)
{
    DatabaseManager::Statement (database, "DELETE FROM playlists WHERE id = ?").bind (id).run();
    load();
}

void MusicLibrary::addToPlaylist (std::int64_t playlist, const std::vector<std::int64_t>& ids)
{
    {
        DatabaseManager::Transaction t (database);
        for (auto id : ids)
            DatabaseManager::Statement (database, "INSERT OR IGNORE INTO playlist_tracks (playlist_id, track_id) VALUES (?, ?)").bind (playlist).bind (id).run();
    }
    sendChangeMessage();
}

void MusicLibrary::removeFromPlaylist (std::int64_t playlist, const std::vector<std::int64_t>& ids)
{
    for (auto id : ids)
        DatabaseManager::Statement (database, "DELETE FROM playlist_tracks WHERE playlist_id = ? AND track_id = ?").bind (playlist).bind (id).run();
    sendChangeMessage();
}

void MusicLibrary::moveInPlaylist (std::int64_t playlist, const std::vector<std::int64_t>& ids, int index)
{
    const auto before = query (View::playlist, playlist, {}, (Column) 0, true);
    const auto moved = [&ids] (std::int64_t id) { return std::find (ids.begin(), ids.end(), id) != ids.end(); };
    std::vector<std::int64_t> order, block;
    size_t target = 0;
    for (size_t i = 0; i < before.size(); ++i)
    {
        if ((int) i < index && ! moved (before[i])) ++target;
        (moved (before[i]) ? block : order).push_back (before[i]);
    }
    order.insert (order.begin() + (std::ptrdiff_t) target, block.begin(), block.end());
    if (order == before)
        return;
    {
        DatabaseManager::Transaction t (database);
        DatabaseManager::Statement (database, "DELETE FROM playlist_tracks WHERE playlist_id = ?").bind (playlist).run();
        for (auto id : order)
            DatabaseManager::Statement (database, "INSERT INTO playlist_tracks (playlist_id, track_id) VALUES (?, ?)").bind (playlist).bind (id).run();
    }
    sendChangeMessage();
}

//==============================================================================
juce::String MusicLibrary::Session::name() const
{
    static const char* const days[] { "So", "Mo", "Di", "Mi", "Do", "Fr", "Sa" };
    const juce::Time t (startedAt);
    return juce::String (days[t.getDayOfWeek()]) + t.formatted (" %d.%m. %H:%M");
}

void MusicLibrary::loadSessions()
{
    sessions.clear();
    DatabaseManager::Statement s (database, "SELECT s.id, s.started_at, COUNT(h.id) FROM sessions s JOIN history h ON h.session_id = s.id GROUP BY s.id ORDER BY s.started_at DESC, s.id DESC");
    while (s.step())
        sessions.push_back ({ s.getInt (0), s.getInt (1), (int) s.getInt (2) });
    tonight = getPlayTimes (currentSession);
}

void MusicLibrary::continueSession()
{
    // Ein Absturz von gestern gehört nicht mehr zum heutigen Abend.
    DatabaseManager::Statement s (database, "SELECT session_id FROM history WHERE played_at > ? ORDER BY id DESC LIMIT 1");
    s.bind (juce::Time::currentTimeMillis() - 6 * 3600 * 1000);
    if (s.step()) currentSession = s.getInt (0);
    loadSessions();
    sendChangeMessage();
}

std::unordered_map<std::int64_t, std::int64_t> MusicLibrary::getPlayTimes (std::int64_t session) const
{
    std::unordered_map<std::int64_t, std::int64_t> times;
    DatabaseManager::Statement s (const_cast<DatabaseManager&> (database), "SELECT track_id, MIN(played_at) FROM history WHERE session_id = ? GROUP BY track_id");
    s.bind (session);
    while (s.step()) times[s.getInt (0)] = s.getInt (1);
    return times;
}

void MusicLibrary::removeFromSession (std::int64_t session, const std::vector<std::int64_t>& ids)
{
    {
        DatabaseManager::Transaction t (database);
        for (auto id : ids)
        {
            // War es doch nur Vorhören, stimmen auch Zähler und "Zuletzt" wieder.
            DatabaseManager::Statement (database, "UPDATE tracks SET play_count = MAX (0, play_count - (SELECT COUNT(*) FROM history WHERE session_id = ? AND track_id = tracks.id)) WHERE id = ?").bind (session).bind (id).run();
            DatabaseManager::Statement (database, "DELETE FROM history WHERE session_id = ? AND track_id = ?").bind (session).bind (id).run();
            DatabaseManager::Statement (database, "UPDATE tracks SET last_played = COALESCE ((SELECT MAX (h.played_at) FROM history h WHERE h.track_id = tracks.id), 0) WHERE id = ?").bind (id).run();
        }
    }
    load();
}

void MusicLibrary::deleteSession (std::int64_t id)
{
    // Zähler und "Zuletzt" der Tracks bleiben: Gespielt wurden sie ja.
    DatabaseManager::Statement (database, "DELETE FROM history WHERE session_id = ?").bind (id).run();
    DatabaseManager::Statement (database, "DELETE FROM sessions WHERE id = ?").bind (id).run();
    if (currentSession == id) currentSession = 0;
    load();
}

juce::String MusicLibrary::toText (const std::vector<std::int64_t>& ids) const
{
    juce::String text;
    for (auto id : ids)
        if (auto* t = find (id))
            text << (t->stored.artist.trim().isNotEmpty() ? t->stored.artist.trim() + " - " : juce::String()) << t->stored.title.trim() << "\r\n";
    return text;
}

void MusicLibrary::loadCover (const juce::File& f, std::function<void (juce::Image)> done)
{
    covers.add ([this, f, done = std::move (done)]
    {
        auto image = Metadata::readCover (f);
        if (image.isValid() && juce::jmax (image.getWidth(), image.getHeight()) > 256)
        {
            const double scale = 256.0 / juce::jmax (image.getWidth(), image.getHeight());
            image = image.rescaled (juce::jmax (1, juce::roundToInt (image.getWidth() * scale)), juce::jmax (1, juce::roundToInt (image.getHeight() * scale)), juce::Graphics::highResamplingQuality);
        }
        post ([image, done] { done (image); });
    });
}

//==============================================================================
StoredTrack MusicLibrary::lookup (const juce::File& f)
{
    const auto* t = find (importNow (f));
    return t != nullptr ? t->stored : StoredTrack();
}

void MusicLibrary::save (const Track& t)
{
    if (t.libraryId == 0)
        return;
    std::array<double, 8> cues;
    for (size_t i = 0; i < cues.size(); ++i) cues[i] = t.meta.hotCues[i].load();
    try
    {
        DatabaseManager::Statement (database, "UPDATE tracks SET bpm = ?, first_beat = ?, music_key = ?, cue = ?, hot_cues = ?, analyzed = CASE WHEN ? THEN 1 ELSE analyzed END WHERE id = ?")
            .bind (t.meta.bpm.load()).bind (t.meta.firstBeat.load()).bind (t.meta.key.load()).bind (t.meta.cue.load()).bind (cuesToText (cues)).bind (t.isComplete())
            .bind (t.libraryId).run();
        reload (t.libraryId);
    }
    catch (const std::exception& e) { report (T8 ("Speichern in der Bibliothek fehlgeschlagen: ") + e.what()); }
}

void MusicLibrary::played (const Track& t, int deck, std::int64_t startedAt)
{
    if (t.libraryId == 0)
        return;
    try
    {
        {
            // Derselbe Track auf einem zweiten Deck ist kein neuer Eintrag.
            DatabaseManager::Statement last (database, "SELECT track_id FROM history WHERE session_id = ? ORDER BY id DESC LIMIT 1");
            last.bind (currentSession);
            if (currentSession != 0 && last.step() && last.getInt (0) == t.libraryId)
                return;
        }
        auto session = currentSession;
        {
            DatabaseManager::Transaction transaction (database);
            if (session == 0)
            {
                DatabaseManager::Statement (database, "INSERT INTO sessions (started_at) VALUES (?)").bind (startedAt).run();
                session = database.lastInsertId();
            }
            DatabaseManager::Statement (database, "INSERT INTO history (track_id, deck, played_at, session_id) VALUES (?, ?, ?, ?)").bind (t.libraryId).bind (deck).bind (startedAt).bind (session).run();
            DatabaseManager::Statement (database, "UPDATE tracks SET play_count = play_count + 1, last_played = ? WHERE id = ?").bind (startedAt).bind (t.libraryId).run();
        }
        currentSession = session;
        loadSessions();
        reload (t.libraryId);
    }
    catch (const std::exception& e) { report (T8 ("Speichern der Historie fehlgeschlagen: ") + e.what()); }
}
}
