#pragma once
#include "LightUi.h"
#include "light/LightManager.h"

/** Namen und Auswahlmenü für die Funktionen, die auf Layouts und in Macros möglich sind. */
namespace dj
{
/** Kurz für eine Taste, z. B. "PARs" oder "Farbwechsel GO". */
juce::String controlTitle (const ControlRegistry&, const LightManager&, const juce::String& id);
/** Ausführlich, z. B. "Gruppe: PARs". */
juce::String controlSentence (const ControlRegistry&, const LightManager&, const juce::String& id);
juce::PopupMenu controlMenu (const ControlRegistry&, const LightManager&, bool forMacro, std::function<void (const juce::String& id)>);
}
