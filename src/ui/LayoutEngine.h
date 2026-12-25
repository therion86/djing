#pragma once
#include <juce_graphics/juce_graphics.h>
#include <array>

namespace dj
{
struct LayoutState
{
    bool fourDecks = false, mixer = true, effects = true, library = true, video = false, waves = true;
    int lowerHeight = 300;          // Wunschhöhe des unteren Bereichs
    double videoShare = 0.5;        // Breitenanteil der Video-Sektion neben der Bibliothek
};

struct LayoutResult
{
    using R = juce::Rectangle<int>;
    R topBar, statusBar, effects, waves, mixer, library, video, lowerSplitter, videoSplitter;
    std::array<R, 4> decks;
};

/** Reine Funktion ohne UI-Zustand. Leere Rechtecke bedeuten "ausgeblendet". */
LayoutResult computeLayout (juce::Rectangle<int> bounds, const LayoutState&);

constexpr int minWindowWidth = 1024, minWindowHeight = 640;
constexpr int minDeckAreaHeight = 326, minLowerHeight = 140;
}
