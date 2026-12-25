#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "settings/SettingsManager.h"

namespace dj
{
/** Tastenbelegung. Liest und schreibt direkt die Einstellungen, daher sehen alle Fenster denselben Stand. */
class KeyMap
{
public:
    struct Action { juce::String id; juce::KeyPress standard; };        // id = Control in der Registry

    explicit KeyMap (SettingsManager& s) : settings (s) {}

    static const std::vector<Action>& actions();
    /** Funktion dieser Taste oder leer. */
    juce::String find (const juce::KeyPress&) const;
    /** Ungültig = keine Taste. */
    juce::KeyPress get (const juce::String& id) const;
    bool isChanged (const juce::String& id) const;

    /** Leer oder der Grund, warum diese Taste fest vergeben ist. */
    static juce::String whyReserved (const juce::KeyPress&);
    /** Nimmt die Taste ihrer bisherigen Funktion weg und liefert deren id. Eine ungültige Taste leert die Belegung. */
    juce::String assign (const juce::String& id, const juce::KeyPress&);
    void resetAll();

    static juce::String describe (const juce::KeyPress&);

private:
    juce::KeyPress get (const Action&) const;
    SettingsManager& settings;
};
}
