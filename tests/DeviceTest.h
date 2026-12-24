#pragma once
#include <juce_core/juce_core.h>

/** Manueller Hardwaretest: --list-devices | --device-test <Treiber> <Gerät> [--loopback] [--silent] */
int runDeviceTool (const juce::StringArray& args);

/** --analyze <Dateien...>: Tempo, Grid und Tonart echter Tracks ausgeben. */
int runAnalyzeTool (const juce::StringArray& files);
int runControllerTool (const juce::StringArray&);
int runLibraryTool (const juce::String& folder);
