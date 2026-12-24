#pragma once
#include "Text.h"
#include <array>
#include <cmath>

namespace dj
{
constexpr std::array<double, 4> pitchRanges { 0.06, 0.08, 0.16, 0.50 };

/** Stufe 0..10 -> 1/32 .. 32 Beats */
inline double loopBeats (double step)       { return std::exp2 (step - 5.0); }
inline juce::String loopSizeText (int step) { return step >= 5 ? juce::String (1 << (step - 5)) : "1/" + juce::String (1 << (5 - step)); }

inline const juce::StringArray& effectNames()
{
    static const juce::StringArray names { "Delay", "Echo", "Reverb", "Flanger", "Phaser", "Filter", "Beat Repeat", "Gater" };
    return names;
}

/** Beschriftung der drei Effekt-Parameter. */
inline juce::StringArray effectParameterNames (int type)
{
    static const juce::StringArray names[] {
        { "TIME", "FEEDB", "TONE" }, { "TIME", "FEEDB", "TONE" }, { "SIZE", "DAMP", "LOWCUT" }, { "RATE", "DEPTH", "FEEDB" },
        { "RATE", "DEPTH", "FEEDB" }, { "RATE", "FREQ", "DEPTH" }, { "SIZE", "DECAY", "GATE" }, { "RATE", "WIDTH", "SHAPE" } };
    return names[juce::jlimit (0, 7, type)];
}

/** Taktteile für die Zeit-Regler der Effekte. */
constexpr std::array<double, 7> effectBeats { 0.125, 0.25, 0.5, 0.75, 1.0, 2.0, 4.0 };

/** Tonart 0..23 als Camelot-Code und Name, z. B. "8A Am". */
inline juce::String keyText (int key)
{
    if (key < 0 || key > 23) return "--";
    static const char* const names[] { "C", "Db", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    const int root = key % 12;
    const bool minor = key >= 12;
    const int fifths = (root * 7) % 12;                 // Schritte im Quintenzirkel ab C
    const int number = (minor ? fifths + 4 : fifths + 7) % 12 + 1;
    return juce::String (number) + (minor ? "A " : "B ") + names[root] + (minor ? "m" : "");
}
}
