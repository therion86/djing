#pragma once
#include <juce_graphics/juce_graphics.h>

namespace dj
{
/** Liest Tags und Cover über das Windows-Eigenschaftensystem. Nur write() verändert Dateien. */
struct Metadata
{
    juce::String title, artist, album, genre;
    double duration = 0.0;

    /** Benötigt COM auf dem aufrufenden Thread (siehe MediaFoundationScope). */
    static Metadata read (const juce::File&);
    static juce::Image readCover (const juce::File&);

    /** Schreibt Titel, Interpret, Album und Genre in die Datei, nur auf ausdrücklichen Wunsch der Person am Pult.
        Geändert wird eine Kopie; sie ersetzt das Original erst, wenn die Tags stimmen und der Ton Sample für Sample gleich ist. */
    static juce::Result write (const juce::File&, const Metadata& wanted);
};
}
