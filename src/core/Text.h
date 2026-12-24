#pragma once
#include <juce_core/juce_core.h>

namespace dj
{
/** Quelltexte sind UTF-8; juce::String (const char*) akzeptiert nur ASCII. */
inline juce::String T8 (const char* utf8) { return juce::String::fromUTF8 (utf8); }
}
