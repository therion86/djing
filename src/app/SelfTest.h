#pragma once
#include <juce_core/juce_core.h>

namespace dj
{
struct AppContext;

/** Prüft die echte Oberfläche in allen Ansichten, schreibt Screenshots und report.txt. Liefert die Fehlerzahl. */
int runUiSelfTest (AppContext&, const juce::File& outputDir);
}
