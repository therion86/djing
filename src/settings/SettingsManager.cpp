#include "SettingsManager.h"
#include "core/Text.h"

namespace dj
{
SettingsManager::SettingsManager (juce::File f) : file (std::move (f))
{
    if (! file.existsAsFile() && ! backupFile().existsAsFile())
        return;

    if (parse (file, values))
        return;

    // Defekte Datei zur Diagnose aufheben, dann auf die Sicherung zurückfallen.
    if (file.existsAsFile())
        file.copyFileTo (file.getSiblingFile (file.getFileName() + ".defekt"));

    loadWarning = parse (backupFile(), values)
        ? T8 ("Die Einstellungsdatei war beschädigt. Die letzte Sicherung wurde wiederhergestellt.")
        : T8 ("Die Einstellungsdatei war beschädigt. Es werden Standardwerte verwendet.");
    dirty = true;
    startTimer (500);
}

SettingsManager::~SettingsManager()
{
    if (dirty)
        save();
}

bool SettingsManager::parse (const juce::File& f, juce::NamedValueSet& out)
{
    juce::var root;
    if (! f.existsAsFile() || juce::JSON::parse (f.loadFileAsString(), root).failed())
        return false;

    auto* object = root.getDynamicObject();
    if (object == nullptr)
        return false;

    out = object->getProperties();
    return true;
}

juce::var SettingsManager::get (const juce::String& key, const juce::var& fallback) const
{
    return values.getWithDefault (key, fallback);
}

void SettingsManager::set (const juce::String& key, const juce::var& value)
{
    if (values.set (key, value))
    {
        dirty = true;
        startTimer (500);
    }
}

void SettingsManager::timerCallback()
{
    stopTimer();
    const auto result = save();
    if (result.failed())
        juce::Logger::writeToLog (result.getErrorMessage());
}

juce::Result SettingsManager::save()
{
    juce::DynamicObject::Ptr root (new juce::DynamicObject());
    for (const auto& v : values)
        root->setProperty (v.name, v.value);

    if (const auto r = file.getParentDirectory().createDirectory(); r.failed())
        return r;

    if (juce::NamedValueSet previous; parse (file, previous))
        file.copyFileTo (backupFile());

    if (! file.replaceWithText (juce::JSON::toString (juce::var (root.get()))))
        return juce::Result::fail ("Einstellungen konnten nicht gespeichert werden: " + file.getFullPathName());

    dirty = false;
    return juce::Result::ok();
}
}
