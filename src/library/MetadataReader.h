#pragma once
#include <juce_graphics/juce_graphics.h>

namespace dj
{
/** Liest Tags und Cover über das Windows-Eigenschaftensystem. Dateien werden nur lesend geöffnet. */
struct Metadata
{
    juce::String title, artist, album, genre;
    double duration = 0.0;

    /** Benötigt COM auf dem aufrufenden Thread (siehe MediaFoundationScope). */
    static Metadata read (const juce::File&);
    static juce::Image readCover (const juce::File&);
};
}
