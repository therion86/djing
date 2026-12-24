#pragma once
#include <juce_events/juce_events.h>

namespace dj
{
/**
    Persistente Einstellungen als JSON. Nur vom Message-Thread verwenden.
    Änderungen werden verzögert gespeichert, die Datei wird atomar ersetzt und der
    letzte gültige Stand als .bak behalten.
*/
class SettingsManager : private juce::Timer
{
public:
    explicit SettingsManager (juce::File settingsFile);
    ~SettingsManager() override;

    juce::var get (const juce::String& key, const juce::var& fallback) const;
    void set (const juce::String& key, const juce::var& value);
    bool contains (const juce::String& key) const { return values.contains (key); }

    juce::Result save();

    /** Leer oder ein verständlicher Hinweis, falls beim Laden etwas repariert werden musste. */
    const juce::String& getLoadWarning() const noexcept { return loadWarning; }
    const juce::File& getFile() const noexcept { return file; }

private:
    void timerCallback() override;
    static bool parse (const juce::File&, juce::NamedValueSet&);
    juce::File backupFile() const { return file.getSiblingFile (file.getFileName() + ".bak"); }

    juce::File file;
    juce::NamedValueSet values;
    juce::String loadWarning;
    bool dirty = false;
};
}
