#pragma once
#include <juce_core/juce_core.h>
#include <atomic>
#include <vector>

namespace dj
{
/** Eine Musikdatei, wie sie im Verzeichnis steht. Zum Ermitteln wird sie nicht geöffnet. */
struct FileEntry
{
    juce::String path;
    std::int64_t size = -1, time = 0;       // time: Windows-FILETIME der letzten Änderung
    bool cloudOnly = false;                 // Platzhalter (OneDrive u. ä.); Öffnen würde einen Download auslösen

    static FileEntry of (const juce::File&);
    bool sameAs (std::int64_t otherSize, std::int64_t otherTime) const noexcept;
};

/**
    Listet alle unterstützten Musikdateien unterhalb eines Ordners.
    Größe und Datum liefert Windows direkt mit der Verzeichnisliste; das macht den Abgleich großer Sammlungen schnell.
    false: Ordner nicht erreichbar (z. B. Laufwerk nicht angeschlossen).
*/
bool scanFolder (const juce::String& root, const std::atomic<bool>& stop, std::vector<FileEntry>& result);
}
