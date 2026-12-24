#pragma once
#include <juce_core/juce_core.h>

struct sqlite3;
struct sqlite3_stmt;

namespace dj
{
/** Dünne Hülle um das SQLite von Windows. Jeder Zugriff erfolgt unter lock. */
class DatabaseManager
{
public:
    /** Öffnet oder erstellt die Datei. Beschädigte Dateien werden beiseitegelegt, siehe getWarning(). */
    explicit DatabaseManager (const juce::File&);
    ~DatabaseManager();

    class Statement
    {
    public:
        Statement (DatabaseManager&, const char* sql);
        ~Statement();
        Statement& bind (const juce::String&);
        Statement& bind (std::int64_t);
        Statement& bind (int v) { return bind ((std::int64_t) v); }
        Statement& bind (bool v) { return bind ((std::int64_t) v); }
        Statement& bind (double);
        /** true, solange Zeilen kommen. */
        bool step();
        /** Führt aus und setzt für die nächste Bindung zurück. */
        void run();
        std::int64_t getInt (int column) const;
        double getDouble (int column) const;
        juce::String getText (int column) const;

    private:
        const juce::ScopedLock lock;
        DatabaseManager& db;
        sqlite3_stmt* statement = nullptr;
        int nextIndex = 1;
    };

    struct Transaction
    {
        explicit Transaction (DatabaseManager&);
        ~Transaction();
    private:
        const juce::ScopedLock lock;
        DatabaseManager& db;
        const int exceptions;
    };

    void execute (const char* sql);
    std::int64_t lastInsertId() const;
    const juce::String& getWarning() const noexcept { return warning; }

    /** Konsistente Sicherungskopie, auch bei laufendem Betrieb. */
    void backupTo (const juce::File&);

private:
    bool open (const juce::File&);
    void migrate();
    [[noreturn]] void fail (const char* what) const;

    juce::CriticalSection mutex;
    sqlite3* handle = nullptr;
    juce::String warning;
};
}
