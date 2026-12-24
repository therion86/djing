#pragma once
#include "ControlRegistry.h"
#include <array>

namespace dj
{
constexpr int numDecks = 4, numHotCues = 8, numFxUnits = 2, numFxParams = 3, numVideoLayers = 3, numClipColumns = 8,
              numLightGroups = 16, numLightPresets = 32, numLightExecutors = 8, numLightPhasers = 24, numLightLayouts = 8, numLightMacros = 16;

/** Registriert sämtliche geplanten Bedienelemente. Ob sie funktionieren, sagt Control::isImplemented(). */
void registerAllControls (ControlRegistry&);

inline juce::String deckId (int deck, const juce::String& what)    { return "deck." + juce::String (deck + 1) + "." + what; }
inline juce::String channelId (int deck, const juce::String& what) { return "mixer.ch." + juce::String (deck + 1) + "." + what; }
inline juce::String fxId (int unit, const juce::String& what)      { return "fx." + juce::String (unit + 1) + "." + what; }
inline juce::String layerId (int layer, const juce::String& what)  { return "video.layer." + juce::String (layer + 1) + "." + what; }
/** Ebene 0 = Songvideo, 1 bis 3 = Clip-Layer. */
inline juce::String videoId (int level, const juce::String& what)  { return level == 0 ? "video.song." + what : layerId (level - 1, what); }
inline juce::String clipId (int layer, int column)                 { return "video.clip." + juce::String (layer + 1) + "." + juce::String (column + 1); }
inline juce::String deckLetter (int deck)                          { return juce::String::charToString ((juce::juce_wchar) ('A' + deck)); }

/** Bedienwerte für ausgewählte Lampen, alle von 0 bis 1. */
struct LightParameter { const char* id; const char* name; const char* label; };
constexpr std::array<LightParameter, 18> lightParameters { {
    { "dimmer", "Dimmer", "DIMMER" }, { "strobe", "Strobe-Tempo", "STROBE" }, { "red", "Rot", "ROT" }, { "green", "Grün", "GRÜN" }, { "blue", "Blau", "BLAU" }, { "white", "Weiß", "WEISS" },
    { "amber", "Amber", "AMBER" }, { "uv", "UV", "UV" }, { "pan", "Pan", "PAN" }, { "tilt", "Tilt", "TILT" }, { "zoom", "Zoom", "ZOOM" }, { "focus", "Fokus", "FOKUS" },
    { "iris", "Iris", "IRIS" }, { "color", "Farbrad", "FARBRAD" }, { "gobo", "Gobo", "GOBO" }, { "prism", "Prisma", "PRISMA" }, { "frost", "Frost", "FROST" }, { "fog", "Nebel", "NEBEL" } } };
inline juce::String lightParameterId (int index) { return juce::String ("light.sel.") + lightParameters[(size_t) index].id; }
inline juce::String lightSlotId (const juce::String& kind, int index) { return "light." + kind + "." + juce::String (index + 1); }      // "group", "preset", "phaser", "layout" oder "macro"
inline juce::String executorId (int index, const juce::String& what) { return "light.exec." + juce::String (index + 1) + "." + what; }
}
