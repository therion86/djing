#pragma once
#include "KeyMap.h"
#include "core/ControlRegistry.h"

namespace dj
{
/** Einstellungen: Tasten ändern. Feld anklicken, Taste drücken; Rechtsklick leert. */
class KeyboardPage : public juce::Component, private juce::ListBoxModel
{
public:
    KeyboardPage (ControlRegistry&, SettingsManager&);
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void focusLost (FocusChangeType) override { stopCapture(); }
    /** Wartet auf die Taste für diese Funktion. */
    void capture (const juce::String& id);
    const juce::String& getMessage() const noexcept { return message; }

private:
    struct Row { juce::String name; juce::StringArray ids; };           // ohne ids eine Überschrift
    int getNumRows() override { return (int) rows.size(); }
    void paintListBoxItem (int row, juce::Graphics&, int w, int h, bool) override;
    void listBoxItemClicked (int row, const juce::MouseEvent&) override;
    juce::Rectangle<int> cell (const Row&, int index, int w, int h) const;
    juce::String nameOf (const juce::String& id) const;
    void stopCapture();
    void show (const juce::String& text) { message = text; repaint(); list.repaint(); }

    ControlRegistry& registry;
    KeyMap keys;
    std::vector<Row> rows;
    juce::String capturing, message;
    juce::ListBox list;
    juce::TextButton reset { "Standard wiederherstellen" };
};
}
