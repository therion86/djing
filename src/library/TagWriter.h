#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <optional>

namespace dj
{
/**
    Titel, Interpret, Album und Genre in MP3, WAV, AIFF und OGG Vorbis.
    Windows beschädigt beim Schreiben von MP3 fremde Felder (Kommentare, eigene Felder anderer Programme) und kann die übrigen
    Formate gar nicht. Hier bleibt alles, was nicht geändert werden soll, Byte für Byte erhalten. Im Zweifel wird abgelehnt.
*/
namespace tagfile
{
    enum Field { title, artist, album, genre, numFields };
    using Values = std::array<juce::String, numFields>;
    using Changes = std::array<std::optional<juce::String>, numFields>;     // nullopt = nicht anfassen, leer = entfernen

    bool handles (const juce::File&);
    /** Liest eingebettete Tags aus WAV und AIFF, die Windows nicht kennt. */
    Values read (const juce::File&);
    /** Schreibt source mit geänderten Tags nach target. Liefert Fehlertext oder leer. */
    juce::String rewrite (const juce::File& source, const juce::File& target, const Changes&);
}
}
