#pragma once
#include <juce_core/juce_core.h>
#include <atomic>
#include <functional>
#include "audio/StoredTrack.h"
#include "video/VideoSync.h"

namespace dj
{
/**
    Eine Playlist zum Mitnehmen auf einen anderen PC: M3U8, die jeder Player lesen kann. Was nur Djing kennt (Cues, Grid,
    Fingerabdruck zum Wiederfinden), steht in Zeilen, die für andere Programme Kommentare sind. Pfade gelten relativ zur Datei.
*/
struct PlaylistFile
{
    struct Video { juce::String path; SongVideo settings; };        // settings.file bleibt leer
    struct Entry
    {
        juce::String path;                                          // leer = die Liste enthält den Song nicht als Datei
        juce::String print, comment, tags;
        juce::String fileName, folder;                              // Name der Datei und des Ordners darüber auf dem ersten PC
        StoredTrack stored;
        double duration = 0.0;
        bool analyzed = false;
        std::vector<Video> videos;
    };
    juce::String name;
    std::vector<Entry> entries;

    bool write (const juce::File&) const;
    /** fail nennt den Grund, warum sich die Datei nicht lesen lässt. */
    static juce::Result read (const juce::File&, PlaylistFile&);
    /** Datei zu einem Pfad aus der Liste. Leer, wenn sie fehlt oder außerhalb des Ordners der Liste läge. */
    static juce::File resolve (const juce::File& list, const juce::String& path);
};

/** Legt eine Kopie in den Ordner und überschreibt dabei nie eine fremde Datei: Ist der Name vergeben, kommt eine Nummer dazu.
    Liegt dieselbe Datei schon dort, wird sie benutzt. refresh: Dabei eine ältere Fassung (z. B. alte Tags) ersetzen. */
struct FileCopy
{
    juce::File file;                                                // leer bei Fehler
    bool copied = false;
    juce::String error;
    bool full = false;                                              // Datenträger voll, weitere Versuche sind sinnlos

    static FileCopy into (const juce::File& folder, const juce::File& source, bool refresh, const std::function<juce::String (const juce::File&)>& fingerprint, const std::atomic<bool>& stop);
};
}
