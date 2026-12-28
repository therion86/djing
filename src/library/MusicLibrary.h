#pragma once
#include <juce_events/juce_events.h>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include "DatabaseManager.h"
#include "FolderScanner.h"
#include "MetadataReader.h"
#include "TagWriter.h"
#include "audio/StoredTrack.h"
#include "video/VideoSync.h"
#include "light/SongLight.h"
#include <optional>

namespace dj
{
struct LibraryTrack
{
    StoredTrack stored;                 // id, Titel, Interpret, Grid, Cues, Tonart
    juce::String path, album, genre, comment, tags, searchText;
    double duration = 0.0;
    int playCount = 0;
    std::int64_t addedAt = 0, lastPlayed = 0;
    bool favorite = false, missing = false, analyzed = false;

    juce::File file() const { return juce::File (path); }
};

/**
    Lokale Musikverwaltung. Öffentliche Methoden: Message-Thread. Einlesen, Suchen nach Dateien und
    Analyse laufen auf eigenen Threads. In Musikdateien schreibt nur writeTags().
*/
class MusicLibrary : public juce::ChangeBroadcaster, public TrackStore
{
public:
    enum class View { all, favorites, history, missing, playlist };
    enum class Column { favorite = 1, title, artist, album, genre, bpm, key, duration, tags, comment, plays, added, lastPlayed, video, tonight, position };
    struct Playlist { std::int64_t id = 0; juce::String name; };
    /** Ein Abend: alles, was zwischen Einschalten und Beenden wirklich gespielt wurde. */
    struct Session { std::int64_t id = 0, startedAt = 0; int tracks = 0; juce::String name() const; };
    static constexpr int historyDays = 60;

    explicit MusicLibrary (const juce::File& databaseFile);
    ~MusicLibrary() override;

    /** Überwachter Musikordner. Neue, geänderte, verschobene und gelöschte Dateien erkennt checkFolders(). */
    struct Folder { std::int64_t id = 0; juce::String path; int tracks = 0; bool available = true; };
    const std::vector<Folder>& getFolders() const { return folders; }
    juce::Result addFolder (const juce::File&);             // beginnt sofort mit dem Einlesen
    void removeFolder (std::int64_t id);                    // die Tracks bleiben in der Bibliothek
    void checkFolders();
    bool isChecking() const { return openChecks.load() > 0; }

    /** Ergebnis des letzten Abgleichs. seconds: reine Prüfzeit ohne das Einlesen neuer Dateien. */
    struct CheckResult { int files = 0, added = 0, changed = 0, moved = 0, missing = 0, restored = 0, failed = 0, cloud = 0; double seconds = -1.0; juce::String text() const; };
    const CheckResult& getLastCheck() const { return lastCheck; }

    /** Gleicht im Hintergrund die Musikordner ab, prüft auf fehlende Dateien, setzt offene Analysen fort und sichert die Datenbank. */
    void startBackgroundWork();

    const LibraryTrack* find (std::int64_t id) const;
    /** listId: Playlist oder Abend der Historie (0 = alle Abende, jeder Track einmal). */
    std::vector<std::int64_t> query (View, std::int64_t listId, const juce::String& search, Column sortBy, bool ascending) const;
    int size() const { return (int) tracks.size(); }
    int openAnalyses() const { return pendingAnalyses.load(); }
    bool isImporting() const { return reading.load() || openImports.load() > 0; }
    struct Progress { int done, total; };
    Progress getImportProgress() const { return { importDone.load(), importTotal.load() }; }

    void import (const juce::Array<juce::File>& filesOrFolders);
    std::int64_t importNow (const juce::File&);             // eine Datei sofort; 0 bei Fehler
    void relocate (std::int64_t id, const juce::File& newFile);
    void searchMissingIn (const juce::File& folder);
    void remove (const std::vector<std::int64_t>&);         // nur aus der Bibliothek, nie von der Platte
    void setFavorite (std::int64_t id, bool);
    /** Schreibt geänderte Angaben (Titel, Interpret, Album, Genre) im Hintergrund in die Musikdatei und danach in die Bibliothek.
        Klappt das Schreiben nicht, bleibt beides unverändert und onMessage nennt den Grund. */
    void writeTags (std::int64_t id, const tagfile::Changes&);
    std::function<void (const LibraryTrack&)> onTagsWritten;
    void setNotes (std::int64_t id, const juce::String& comment, const juce::String& tags);
    void analyzeAgain (const std::vector<std::int64_t>&);

    /** Von Hand zugeordnete Videos eines Tracks. nullopt = automatische Suche, leer = bewusst ohne Video. */
    std::optional<std::vector<SongVideo>> getVideos (std::int64_t id) const;
    void setVideos (std::int64_t id, const std::optional<std::vector<SongVideo>>&);
    /** Selbst gefundene Anpassung eines Videos an diesen Song; gilt, solange sich die Videodatei nicht ändert. */
    std::optional<SongVideo> getVideoFit (std::int64_t id, const juce::File& video) const;
    void setVideoFit (std::int64_t id, const SongVideo&);
    /** Tracks, zu denen der VideoManager selbst ein Video findet; nur für die Anzeige, nicht gespeichert. */
    void setFoundVideos (std::unordered_set<std::int64_t> ids) { if (std::exchange (foundVideos, ids) != ids) sendChangeMessage(); }
    void setFoundVideo (std::int64_t id, bool found);
    /** Zahl der Videos dieses Tracks. automatic: nicht von Hand zugeordnet, sondern über den Dateinamen gefunden. */
    struct VideoCount { int count = 0; bool automatic = false; };
    VideoCount countVideos (std::int64_t id) const;
    std::uint32_t getVideoRevision() const { return videoRevision; }       // steigt mit jeder Änderung
    /** Lichteinsätze eines Tracks, nach Zeit sortiert. */
    std::vector<SongLight> getLights (std::int64_t id) const;
    void setLights (std::int64_t id, std::vector<SongLight>);

    const std::vector<Playlist>& getPlaylists() const { return playlists; }
    std::int64_t createPlaylist (const juce::String& name);
    void renamePlaylist (std::int64_t id, const juce::String& name);
    void deletePlaylist (std::int64_t id);
    void addToPlaylist (std::int64_t playlist, const std::vector<std::int64_t>&);
    void removeFromPlaylist (std::int64_t playlist, const std::vector<std::int64_t>&);
    /** Verschiebt Tracks innerhalb der Playlist vor die Stelle index (gezählt vor dem Verschieben). */
    void moveInPlaylist (std::int64_t playlist, const std::vector<std::int64_t>&, int index);

    /** Abende mit gespielten Tracks, der neueste zuerst. Ältere als historyDays löscht der nächste Start. */
    const std::vector<Session>& getSessions() const { return sessions; }
    /** Wann der Track in diesem Lauf gespielt wurde, 0 = noch nicht. */
    std::int64_t playedTonight (std::int64_t id) const { const auto it = tonight.find (id); return it != tonight.end() ? it->second : 0; }
    /** Nach einem Absturz: Der Abend geht weiter, statt neu zu beginnen. */
    void continueSession();
    /** Wann jeder Track an diesem Abend lief (ms seit 1970). */
    std::unordered_map<std::int64_t, std::int64_t> getPlayTimes (std::int64_t session) const;
    void removeFromSession (std::int64_t session, const std::vector<std::int64_t>&);
    void deleteSession (std::int64_t id);
    /** Eine Zeile je Track in der Form "Interpret - Titel". */
    juce::String toText (const std::vector<std::int64_t>&) const;

    /** Lädt das Cover im Hintergrund und meldet es auf dem Message-Thread. */
    void loadCover (const juce::File&, std::function<void (juce::Image)>);

    // TrackStore
    StoredTrack lookup (const juce::File&) override;
    void save (const Track&) override;
    void played (const Track&, int deck, std::int64_t startedAt) override;

    std::function<void (const juce::String&)> onMessage;
    const juce::String& getWarning() const { return database.getWarning(); }

private:
    /** Arbeitet Aufträge nacheinander ab. */
    class Worker : private juce::Thread
    {
    public:
        Worker (const juce::String& name, juce::Thread::Priority);
        ~Worker() override;
        void add (std::function<void()>);
        void stop();
        bool stopping() const { return threadShouldExit(); }
    private:
        void run() override;
        juce::CriticalSection lock;
        std::deque<std::function<void()>> jobs;
    };

    void load();
    void reload (std::int64_t id);
    void post (std::function<void()>);                      // Worker -> Message-Thread
    void report (const juce::String&);
    void queueAnalysis (std::int64_t id);
    LibraryTrack readRow (DatabaseManager::Statement&) const;

    struct Known { std::int64_t id, size, time; bool missing, seen; };
    using KnownFiles = std::unordered_map<juce::String, Known>;     // Schlüssel: Pfad in Kleinbuchstaben
    struct Candidate { FileEntry entry; std::int64_t id = 0; };     // id 0 = neu, sonst geänderte Datei
    struct Prepared { Candidate candidate; juce::String print; Metadata meta; };
    enum class Stored { unchanged, added, moved, changed, failed };

    KnownFiles loadKnown();
    void compare (const std::vector<FileEntry>&, KnownFiles&, std::vector<Candidate>&, std::vector<std::int64_t>& touched, CheckResult&);
    void readFiles (const std::vector<Candidate>&, CheckResult&);
    static Prepared prepare (Candidate);
    Stored store (const Prepared&, std::int64_t& id);
    void check (bool atStart);
    void refreshTracks (const std::vector<std::int64_t>&);
    void loadFolders();
    void loadSessions();
    static juce::String fingerprint (const juce::File&);

    const juce::File databaseFile;
    DatabaseManager database;
    std::vector<LibraryTrack> tracks;
    std::unordered_map<std::int64_t, size_t> indexOf;
    std::vector<Playlist> playlists;
    std::vector<Session> sessions;
    std::unordered_map<std::int64_t, std::int64_t> tonight;     // getPlayTimes (currentSession)
    std::int64_t currentSession = 0;                    // 0 = in diesem Lauf ist noch nichts gespielt
    std::unordered_map<std::int64_t, std::vector<SongVideo>> songVideos;
    std::unordered_map<std::int64_t, std::vector<SongLight>> songLights;
    std::unordered_set<std::int64_t> foundVideos;
    std::uint32_t videoRevision = 1;
    std::vector<Folder> folders;
    CheckResult lastCheck;
    std::unordered_set<std::int64_t> queued;            // offene Analysen (Message-Thread)
    std::atomic<int> pendingAnalyses { 0 }, openChecks { 0 }, openImports { 0 }, importDone { 0 }, importTotal { 0 };
    std::atomic<bool> reading { false }, stopAll { false };
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    Worker files, covers;
    std::vector<std::unique_ptr<Worker>> analysis;      // mehrere, damit große Sammlungen nicht tagelang rechnen
    size_t nextAnalysis = 0;
};
}
