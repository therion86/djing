#include "DatabaseManager.h"
#include "core/Text.h"
#include <winsqlite/winsqlite3.h>
#include <exception>
#include <stdexcept>

namespace dj
{
DatabaseManager::DatabaseManager (const juce::File& file)
{
    file.getParentDirectory().createDirectory();
    if (! open (file))
    {
        sqlite3_close (handle);
        handle = nullptr;

        // Nie löschen: Die alte Datei bleibt für eine Rettung erhalten.
        const auto suffix = juce::Time::getCurrentTime().formatted (".defekt-%Y%m%d-%H%M%S");
        for (auto* extension : { "", "-wal", "-shm" })
            if (auto f = file.getSiblingFile (file.getFileName() + extension); f.existsAsFile())
                f.moveFileTo (file.getSiblingFile (file.getFileName() + suffix + extension));

        const auto backup = file.getSiblingFile (file.getFileName() + ".bak");
        warning = T8 ("Die Bibliothek war beschädigt und wurde neu angelegt. Die alte Datei wurde aufgehoben.");
        if (backup.existsAsFile() && backup.copyFileTo (file) && open (file))
        {
            warning = T8 ("Die Bibliothek war beschädigt. Die letzte Sicherung wurde wiederhergestellt.");
        }
        else
        {
            sqlite3_close (handle);
            handle = nullptr;
            file.deleteFile();      // höchstens die Kopie der unbrauchbaren Sicherung
            if (! open (file))
                fail ("Datenbank");
        }
    }
    migrate();
}

DatabaseManager::~DatabaseManager() { sqlite3_close (handle); }

bool DatabaseManager::open (const juce::File& file)
{
    if (sqlite3_open_v2 (file.getFullPathName().toRawUTF8(), &handle, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK)
        return false;
    sqlite3_busy_timeout (handle, 5000);
    try
    {
        bool ok = false;
        {
            Statement check (*this, "PRAGMA quick_check(1)");
            ok = check.step() && check.getText (0) == "ok";
        }
        if (ok)
        {
            execute ("PRAGMA journal_mode=WAL");
            execute ("PRAGMA synchronous=NORMAL");
            execute ("PRAGMA foreign_keys=ON");
        }
        return ok;
    }
    catch (const std::exception&) { return false; }
}

void DatabaseManager::migrate()
{
    int version = 0;
    {
        Statement s (*this, "PRAGMA user_version");
        if (s.step()) version = (int) s.getInt (0);
    }
    if (version < 1)
    {
        Transaction t (*this);
        execute (R"(
            CREATE TABLE tracks (
                id INTEGER PRIMARY KEY, path TEXT NOT NULL UNIQUE COLLATE NOCASE, fingerprint TEXT NOT NULL DEFAULT '',
                title TEXT NOT NULL DEFAULT '', artist TEXT NOT NULL DEFAULT '', album TEXT NOT NULL DEFAULT '', genre TEXT NOT NULL DEFAULT '',
                comment TEXT NOT NULL DEFAULT '', tags TEXT NOT NULL DEFAULT '', duration REAL NOT NULL DEFAULT 0,
                bpm REAL NOT NULL DEFAULT 0, first_beat REAL NOT NULL DEFAULT 0, music_key INTEGER NOT NULL DEFAULT -1,
                cue REAL NOT NULL DEFAULT 0, hot_cues TEXT NOT NULL DEFAULT '', favorite INTEGER NOT NULL DEFAULT 0,
                play_count INTEGER NOT NULL DEFAULT 0, added_at INTEGER NOT NULL DEFAULT 0,
                missing INTEGER NOT NULL DEFAULT 0, analyzed INTEGER NOT NULL DEFAULT 0);
            CREATE INDEX tracks_fingerprint ON tracks (fingerprint);
            CREATE TABLE playlists (id INTEGER PRIMARY KEY, name TEXT NOT NULL);
            CREATE TABLE playlist_tracks (
                id INTEGER PRIMARY KEY, playlist_id INTEGER NOT NULL REFERENCES playlists (id) ON DELETE CASCADE,
                track_id INTEGER NOT NULL REFERENCES tracks (id) ON DELETE CASCADE, UNIQUE (playlist_id, track_id));
            CREATE TABLE history (
                id INTEGER PRIMARY KEY, track_id INTEGER NOT NULL REFERENCES tracks (id) ON DELETE CASCADE,
                deck INTEGER NOT NULL, played_at INTEGER NOT NULL);
            CREATE INDEX history_track ON history (track_id, played_at);
            PRAGMA user_version = 1;)");
    }
    if (version < 2)
    {
        // Größe -1: Stand der Datei noch unbekannt, wird beim ersten Abgleich übernommen.
        Transaction t (*this);
        execute (R"(
            ALTER TABLE tracks ADD COLUMN file_size INTEGER NOT NULL DEFAULT -1;
            ALTER TABLE tracks ADD COLUMN file_time INTEGER NOT NULL DEFAULT 0;
            CREATE TABLE folders (id INTEGER PRIMARY KEY, path TEXT NOT NULL UNIQUE COLLATE NOCASE);
            CREATE TABLE ignored (path TEXT PRIMARY KEY COLLATE NOCASE);
            PRAGMA user_version = 2;)");
    }
    if (version < 3)
    {
        // Eine Zeile mit leerem Pfad bedeutet: bewusst kein Video, auch nicht automatisch.
        Transaction t (*this);
        execute (R"(
            CREATE TABLE track_videos (
                id INTEGER PRIMARY KEY, track_id INTEGER NOT NULL REFERENCES tracks (id) ON DELETE CASCADE, path TEXT NOT NULL,
                song_offset REAL NOT NULL DEFAULT 0, video_start REAL NOT NULL DEFAULT 0, video_end REAL NOT NULL DEFAULT 0, looped INTEGER NOT NULL DEFAULT 1);
            CREATE INDEX track_videos_track ON track_videos (track_id);
            PRAGMA user_version = 3;)");
    }
    if (version < 4)
    {
        Transaction t (*this);
        execute (R"(
            CREATE TABLE track_lights (
                id INTEGER PRIMARY KEY, track_id INTEGER NOT NULL REFERENCES tracks (id) ON DELETE CASCADE,
                song_offset REAL NOT NULL, executor INTEGER NOT NULL, cue INTEGER NOT NULL);
            CREATE INDEX track_lights_track ON track_lights (track_id);
            PRAGMA user_version = 4;)");
    }
    if (version < 5)
    {
        // video_fits: selbst gefundene Anpassung eines Videos an einen Song. track_videos enthält nur, was von Hand eingestellt ist.
        Transaction t (*this);
        execute (R"(
            ALTER TABLE track_videos ADD COLUMN speed REAL NOT NULL DEFAULT 1;
            ALTER TABLE track_videos ADD COLUMN cuts TEXT NOT NULL DEFAULT '';
            ALTER TABLE track_videos ADD COLUMN fit INTEGER NOT NULL DEFAULT 0;
            CREATE TABLE video_fits (
                track_id INTEGER NOT NULL REFERENCES tracks (id) ON DELETE CASCADE, path TEXT NOT NULL, stamp TEXT NOT NULL,
                song_offset REAL NOT NULL, speed REAL NOT NULL, cuts TEXT NOT NULL, fit INTEGER NOT NULL, PRIMARY KEY (track_id, path));
            PRAGMA user_version = 5;)");
    }
    if (version < 6)
    {
        // sessions: ein Abend, vom Einschalten bis zum Beenden. Alte Einträge werden nach Pausen von mehr als sechs Stunden getrennt.
        Transaction t (*this);
        execute (R"(
            CREATE TABLE sessions (id INTEGER PRIMARY KEY, started_at INTEGER NOT NULL);
            ALTER TABLE history ADD COLUMN session_id INTEGER NOT NULL DEFAULT 0;
            CREATE INDEX history_session ON history (session_id);
            ALTER TABLE tracks ADD COLUMN last_played INTEGER NOT NULL DEFAULT 0;
            UPDATE tracks SET last_played = COALESCE ((SELECT MAX (h.played_at) FROM history h WHERE h.track_id = tracks.id), 0);)");
        std::vector<std::pair<std::int64_t, std::int64_t>> old;
        for (Statement s (*this, "SELECT id, played_at FROM history ORDER BY played_at, id"); s.step();)
            old.push_back ({ s.getInt (0), s.getInt (1) });
        std::int64_t session = 0, last = 0;
        for (auto& [id, time] : old)
        {
            if (session == 0 || time - last > 6 * 3600 * 1000)
            {
                Statement (*this, "INSERT INTO sessions (started_at) VALUES (?)").bind (time).run();
                session = lastInsertId();
            }
            last = time;
            Statement (*this, "UPDATE history SET session_id = ? WHERE id = ?").bind (session).bind (id).run();
        }
        execute ("PRAGMA user_version = 6");
    }
    if (version < 7)
    {
        // Die Analyse erkennt jetzt auch von Hand gespielte Tempi: Songs ohne Tempo kommen noch einmal dran, alles andere bleibt.
        Transaction t (*this);
        execute (R"(
            UPDATE tracks SET analyzed = 0 WHERE bpm <= 0;
            PRAGMA user_version = 7;)");
    }
}

void DatabaseManager::fail (const char* what) const
{
    throw std::runtime_error (std::string (what) + ": " + (handle != nullptr ? sqlite3_errmsg (handle) : "nicht geoeffnet"));
}

void DatabaseManager::execute (const char* sql)
{
    const juce::ScopedLock sl (mutex);
    if (sqlite3_exec (handle, sql, nullptr, nullptr, nullptr) != SQLITE_OK)
        fail (sql);
}

std::int64_t DatabaseManager::lastInsertId() const { return sqlite3_last_insert_rowid (handle); }

void DatabaseManager::backupTo (const juce::File& target)
{
    // Erst vollständig schreiben, dann ersetzen: Es gibt immer eine gültige Sicherung.
    const auto temp = target.getSiblingFile (target.getFileName() + ".neu");
    temp.deleteFile();
    Statement (*this, "VACUUM INTO ?").bind (temp.getFullPathName()).run();
    temp.replaceFileIn (target);
}

DatabaseManager::Statement::Statement (DatabaseManager& d, const char* sql) : lock (d.mutex), db (d)
{
    if (sqlite3_prepare_v2 (db.handle, sql, -1, &statement, nullptr) != SQLITE_OK)
        db.fail (sql);
}

DatabaseManager::Statement::~Statement() { sqlite3_finalize (statement); }

DatabaseManager::Statement& DatabaseManager::Statement::bind (const juce::String& v)
{
    sqlite3_bind_text (statement, nextIndex++, v.toRawUTF8(), -1, SQLITE_TRANSIENT);
    return *this;
}

DatabaseManager::Statement& DatabaseManager::Statement::bind (std::int64_t v) { sqlite3_bind_int64 (statement, nextIndex++, v); return *this; }
DatabaseManager::Statement& DatabaseManager::Statement::bind (double v)       { sqlite3_bind_double (statement, nextIndex++, v); return *this; }

bool DatabaseManager::Statement::step()
{
    const int r = sqlite3_step (statement);
    if (r != SQLITE_ROW && r != SQLITE_DONE)
        db.fail ("Datenbankzugriff");
    return r == SQLITE_ROW;
}

void DatabaseManager::Statement::run()
{
    while (step()) {}
    sqlite3_reset (statement);
    nextIndex = 1;
}

std::int64_t DatabaseManager::Statement::getInt (int c) const { return sqlite3_column_int64 (statement, c); }
double DatabaseManager::Statement::getDouble (int c) const    { return sqlite3_column_double (statement, c); }
juce::String DatabaseManager::Statement::getText (int c) const
{
    return juce::String::fromUTF8 (reinterpret_cast<const char*> (sqlite3_column_text (statement, c)), sqlite3_column_bytes (statement, c));
}

DatabaseManager::Transaction::Transaction (DatabaseManager& d) : lock (d.mutex), db (d), exceptions (std::uncaught_exceptions())
{
    db.execute ("BEGIN IMMEDIATE");
}

DatabaseManager::Transaction::~Transaction()
{
    try { db.execute (std::uncaught_exceptions() > exceptions ? "ROLLBACK" : "COMMIT"); }
    catch (const std::exception& e) { juce::Logger::writeToLog (e.what()); }
}
}
