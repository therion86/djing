// Playlists auf einen anderen PC mitnehmen (Teil von MusicLibrary).
#include "MusicLibrary.h"
#include "audio/AudioDecoder.h"
#include "core/Text.h"

namespace dj
{
static juce::String nameKey (const juce::String& artist, const juce::String& title) { return (artist.trim() + "\n" + title.trim()).toLowerCase(); }
static juce::String nameOf (const StoredTrack& t) { return t.artist.isNotEmpty() ? t.artist + " - " + t.title : t.title; }

void MusicLibrary::beginTransfer (int steps, bool exporting)
{
    importDone = 0;
    importTotal = steps;
    exportRunning = exporting;
    post ([this] { sendChangeMessage(); });
}

void MusicLibrary::exportPlaylist (std::int64_t playlistId, const juce::File& target, ExportKind kind, VideoFinder findVideo, std::function<void (const TransferReport&)> done)
{
    struct Song { LibraryTrack track; std::vector<SongVideo> videos; bool search = false; };
    std::vector<Song> songs;
    for (const auto id : query (View::playlist, playlistId, {}, (Column) 0, true))
    {
        Song s { *find (id), {}, false };
        const auto videos = getVideos (id);
        if (videos.has_value()) s.videos = *videos;
        s.search = ! videos.has_value();                        // nur wo nichts von Hand festgelegt ist
        songs.push_back (std::move (s));
    }
    juce::String name;
    for (auto& p : playlists) if (p.id == playlistId) name = p.name;

    ++openImports;
    sendChangeMessage();
    files.add ([this, target, kind, name, songs = std::move (songs), findVideo = std::move (findVideo), done = std::move (done)]
    {
        TransferReport report;
        report.name = name;
        const juce::ScopeGuard finished { [&] { exportRunning = false; importTotal = 0; --openImports; post ([this, report, done] { sendChangeMessage(); if (done) done (report); }); } };
        beginTransfer ((int) songs.size(), true);

        // Ein Ordner je Playlist. Ein zweiter Export ergänzt ihn; was schon dort liegt, wird nicht noch einmal kopiert.
        auto fileName = juce::File::createLegalFileName (name).trim().trimCharactersAtEnd (". ");
        if (fileName.isEmpty()) fileName = "Playlist";
        const bool inside = target.getFileName().equalsIgnoreCase (fileName) && target.getChildFile (fileName + ".m3u8").existsAsFile();
        const auto folder = kind == ExportKind::list || inside ? target : target.getChildFile (fileName);
        report.file = kind == ExportKind::list ? target : folder.getChildFile (fileName + ".m3u8");
        const auto print = [] (const juce::File& f) { return fingerprint (f); };
        const auto copy = [&] (const juce::File& f, const char* sub) -> juce::String
        {
            const auto c = FileCopy::into (*sub != 0 ? folder.getChildFile (sub) : folder, f, true, print, stopAll);
            if (c.error.isNotEmpty()) report.problems.add (c.error);
            if (c.full) report.error = c.error;
            if (c.copied) ++report.copied;
            return c.file != juce::File() ? (*sub != 0 ? juce::String (sub) + "\\" : juce::String()) + c.file.getFileName() : juce::String();
        };

        PlaylistFile list;
        list.name = name;
        for (auto& s : songs)
        {
            if (stopAll) return;
            const auto file = s.track.file();
            PlaylistFile::Entry e;
            e.stored = s.track.stored;
            e.comment = s.track.comment;
            e.tags = s.track.tags;
            e.duration = s.track.duration;
            e.analyzed = s.track.analyzed;
            e.print = fingerprint (file);
            e.fileName = file.getFileName();
            e.folder = file.getParentDirectory().getFileName();
            if (e.print.isEmpty())
                report.problems.add (T8 ("Datei fehlt: ") + nameOf (s.track.stored));
            else if (kind != ExportKind::list)
                e.path = copy (file, "");
            if (kind == ExportKind::withVideos && e.print.isNotEmpty() && report.error.isEmpty())
            {
                auto videos = s.videos;
                if (s.search && findVideo)
                    if (const auto v = findVideo (s.track); v != juce::File() && v != file) videos.push_back ({ v });
                for (auto& v : videos)
                    if (v.file == file)                     // der Song ist sein eigenes Video
                        continue;
                    else if (const auto path = copy (v.file, "Videos"); path.isNotEmpty())
                    {
                        PlaylistFile::Video x { path, v };
                        x.settings.file = juce::File();
                        e.videos.push_back (std::move (x));
                    }
            }
            if (report.error.isNotEmpty()) return;          // voll: Die bisherige Liste auf dem Stick bleibt, wie sie ist.
            list.entries.push_back (std::move (e));
            ++report.songs;
            ++importDone;
            post ([this] { sendChangeMessage(); });
        }
        if (! list.write (report.file))
            report.error = T8 ("Playlist nicht gespeichert: ") + report.file.getFullPathName();
    });
}

MusicLibrary::ImportPlan::Count MusicLibrary::ImportPlan::count() const
{
    Count c;
    for (auto& s : songs)
        if (s.id != 0)                    ++c.here;
        else if (! s.choices.empty())     ++c.open;
        else if (s.file == juce::File())  ++c.missing;
        else                              { ++c.toCopy; c.bytes += s.file.getSize(); }
    return c;
}

juce::Array<juce::File> MusicLibrary::findPlaylistFiles (const juce::File& folder)
{
    const auto in = [] (const juce::File& f)
    {
        juce::Array<juce::File> found;
        for (auto& file : f.findChildFiles (juce::File::findFiles, false, "*.m3u8"))
        {
            juce::FileInputStream s (file);
            if (s.openedOk() && s.readNextLine().contains ("#EXTM3U") && s.readNextLine().startsWith ("#DJING:")) found.add (file);
        }
        return found;
    };
    auto found = in (folder);
    if (found.isEmpty())
        for (auto& f : folder.findChildFiles (juce::File::findDirectories, false))
            found.addArray (in (f));
    return found;
}

void MusicLibrary::planImport (const juce::File& source, std::function<void (std::shared_ptr<ImportPlan>, juce::String)> done)
{
    files.add ([this, source, done = std::move (done)]
    {
        auto plan = std::make_shared<ImportPlan>();
        plan->source = source;
        if (const auto r = PlaylistFile::read (source, plan->list); r.failed())
            return post ([done, why = r.getErrorMessage()] { done (nullptr, why); });

        struct Row { std::int64_t id; juce::String path; double duration; };
        std::unordered_map<juce::String, std::vector<Row>> byPrint, byName, byFile;
        {
            DatabaseManager::Statement s (database, "SELECT id, path, duration, fingerprint, artist, title FROM tracks ORDER BY missing, id");
            while (s.step())
            {
                const Row row { s.getInt (0), s.getText (1), s.getDouble (2) };
                if (const auto print = s.getText (3); print.isNotEmpty()) byPrint[print].push_back (row);
                byFile[juce::File (row.path).getFileName().toLowerCase()].push_back (row);
                byName[nameKey (s.getText (4), s.getText (5))].push_back (row);
            }
        }
        for (auto& e : plan->list.entries)
        {
            if (stopAll) return;
            ImportPlan::Song song;
            const auto look = [&] (auto& map, const juce::String& key, double tolerance)
            {
                if (const auto it = map.find (key); it != map.end() && song.id == 0)
                    for (auto& row : it->second)
                        if (song.id == 0 && std::abs (row.duration - e.duration) <= tolerance && juce::File (row.path).existsAsFile())
                        {
                            song.id = row.id;
                            song.sameSound = std::abs (row.duration - e.duration) < 0.1;
                        }
            };
            if (e.print.isNotEmpty()) { look (byPrint, e.print, 1.0e9); song.sameSound = song.id != 0; }
            // Andere Tags oder anderes Format: Ohne Interpret ist der Titel oft nur ein Dateiname, dann zählt die Länge strenger.
            if (e.stored.title.trim().isNotEmpty()) look (byName, nameKey (e.stored.artist, e.stored.title), e.stored.artist.trim().isNotEmpty() ? 2.0 : 0.5);
            if (song.id == 0)
            {
                song.file = PlaylistFile::resolve (source, e.path);
                if (song.file != juce::File() && ! AudioDecoder::isSupported (song.file)) song.file = juce::File();
                // Gleicher Dateiname: eindeutig nur, wenn auch die Länge passt. Bei mehreren entscheidet der Ordner darüber.
                std::vector<Row> named, fitting, sameFolder;
                if (const auto it = byFile.find (e.fileName.toLowerCase()); e.fileName.isNotEmpty() && it != byFile.end())
                    for (auto& row : it->second)
                        if (juce::File (row.path).existsAsFile()) named.push_back (row);
                for (auto& row : named)
                    if (row.duration > 0.0 && std::abs (row.duration - e.duration) <= 2.0) fitting.push_back (row);
                for (auto& row : fitting)
                    if (juce::File (row.path).getParentDirectory().getFileName().equalsIgnoreCase (e.folder)) sameFolder.push_back (row);
                if (const auto* sure = fitting.size() == 1 ? &fitting.front() : sameFolder.size() == 1 ? &sameFolder.front() : nullptr)
                {
                    song.id = sure->id;
                    song.sameSound = std::abs (sure->duration - e.duration) < 0.1;
                }
                else
                    for (auto& row : fitting.empty() ? named : fitting) song.choices.push_back (row.id);
            }
            for (auto& v : e.videos)
                plan->videos += PlaylistFile::resolve (source, v.path) != juce::File() ? 1 : 0;
            plan->songs.push_back (std::move (song));
        }
        post ([this, plan, done]
        {
            for (auto& p : playlists)
                if (plan->existing == 0 && p.name.trim().equalsIgnoreCase (plan->list.name)) plan->existing = p.id;
            done (plan, {});
        });
    });
}

/** Cues und Grid kommen nur dazu, wenn der Song hier noch keine eigenen Cues hat. */
void MusicLibrary::applyEntry (std::int64_t id, const PlaylistFile::Entry& e, bool sameSound, bool fresh)
{
    auto cues = cuesToText (e.stored.hotCues);
    bool own = false;
    {
        DatabaseManager::Statement s (database, "SELECT cue, hot_cues FROM tracks WHERE id = ?");
        s.bind (id);
        if (! s.step()) return;
        own = s.getDouble (0) != 0.0;
        for (auto& c : juce::StringArray::fromTokens (s.getText (1), ",", {})) own = own || c.getDoubleValue() >= 0.0;
    }
    if (sameSound && ! own)
    {
        DatabaseManager::Statement (database, "UPDATE tracks SET cue = ?, hot_cues = ? WHERE id = ?").bind (e.stored.cue).bind (cues).bind (id).run();
        if (e.stored.bpm > 0.0)
            DatabaseManager::Statement (database, "UPDATE tracks SET bpm = ?, first_beat = ? WHERE id = ?").bind (e.stored.bpm).bind (e.stored.firstBeat).bind (id).run();
    }
    DatabaseManager::Statement (database, "UPDATE tracks SET music_key = CASE WHEN music_key >= 0 THEN music_key ELSE ? END, comment = CASE WHEN comment <> '' THEN comment ELSE ? END, "
                                          "tags = CASE WHEN tags <> '' THEN tags ELSE ? END WHERE id = ?").bind (e.stored.key).bind (e.comment).bind (e.tags).bind (id).run();
    if (fresh && e.analyzed)
        DatabaseManager::Statement (database, "UPDATE tracks SET analyzed = 1, duration = ? WHERE id = ?").bind (e.duration).bind (id).run();
}

void MusicLibrary::runImport (std::shared_ptr<ImportPlan> plan, const juce::File& musicFolder, const juce::File& videoFolder, bool replace, std::function<void (const TransferReport&)> done)
{
    ++openImports;
    sendChangeMessage();
    files.add ([this, plan, musicFolder, videoFolder, replace, done = std::move (done)]
    {
        TransferReport report;
        report.name = plan->list.name;
        report.file = plan->source;
        std::vector<std::int64_t> ids;
        std::vector<std::pair<std::int64_t, std::vector<SongVideo>>> videos;
        const auto print = [] (const juce::File& f) { return fingerprint (f); };
        beginTransfer ((int) plan->songs.size(), false);
        for (size_t i = 0; i < plan->songs.size() && ! stopAll; ++i)
        {
            const auto& e = plan->list.entries[i];
            auto song = plan->songs[i];
            try
            {
                if (song.id == 0 && song.file != juce::File() && report.error.isEmpty())
                {
                    const auto c = FileCopy::into (musicFolder, song.file, false, print, stopAll);
                    if (c.error.isNotEmpty()) report.problems.add (c.error);
                    if (c.full) report.error = c.error;
                    if (c.file != juce::File())
                    {
                        DatabaseManager::Statement (database, "DELETE FROM ignored WHERE path = ?").bind (c.file.getFullPathName()).run();
                        const auto how = store (prepare ({ FileEntry::of (c.file), 0 }), song.id);
                        if (how == Stored::failed) { song.id = 0; report.problems.add (c.file.getFileName() + ": nicht lesbar"); }
                        else
                        {
                            applyEntry (song.id, e, true, how == Stored::added);
                            report.copied += c.copied ? 1 : 0;
                        }
                    }
                }
                else if (song.id != 0)
                    applyEntry (song.id, e, song.sameSound, false);
                else if (report.error.isEmpty())
                    report.problems.add (T8 ("Nicht gefunden: ") + nameOf (e.stored));

                if (song.id != 0)
                {
                    ids.push_back (song.id);
                    bool own = false;
                    {
                        DatabaseManager::Statement s (database, "SELECT 1 FROM track_videos WHERE track_id = ?");
                        s.bind (song.id);
                        own = s.step();
                    }
                    std::vector<SongVideo> found;
                    for (auto& v : e.videos)
                        if (const auto file = PlaylistFile::resolve (plan->source, v.path); ! own && file != juce::File() && report.error.isEmpty())
                        {
                            const auto c = FileCopy::into (videoFolder, file, false, print, stopAll);
                            if (c.error.isNotEmpty()) report.problems.add (c.error);
                            if (c.full) report.error = c.error;
                            if (c.file == juce::File()) continue;
                            auto x = v.settings;
                            x.file = c.file;
                            found.push_back (std::move (x));
                        }
                    if (! found.empty()) videos.emplace_back (song.id, std::move (found));
                }
            }
            catch (const std::exception& ex) { report.problems.add (nameOf (e.stored) + ": " + ex.what()); }
            ++importDone;
            post ([this] { sendChangeMessage(); });
        }
        report.songs = (int) ids.size();
        importTotal = 0;
        --openImports;
        post ([this, plan, report, ids, videos, replace, done]() mutable
        {
            refreshTracks (ids);
            // Bricht der Import ab, bleibt eine schon vorhandene Playlist unverändert.
            if (report.error.isEmpty() && ! ids.empty())
            {
                const bool exists = std::any_of (playlists.begin(), playlists.end(), [&] (auto& p) { return p.id == plan->existing; });
                report.playlist = replace && exists ? plan->existing : createPlaylist (plan->list.name);
                {
                    DatabaseManager::Transaction t (database);
                    DatabaseManager::Statement (database, "DELETE FROM playlist_tracks WHERE playlist_id = ?").bind (report.playlist).run();
                    for (auto id : ids)
                        DatabaseManager::Statement (database, "INSERT OR IGNORE INTO playlist_tracks (playlist_id, track_id) VALUES (?, ?)").bind (report.playlist).bind (id).run();
                }
            }
            for (auto& [id, list] : videos) setVideos (id, list);
            loadFolders();
            if (done) done (report);
        });
    });
}
}
