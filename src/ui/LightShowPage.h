#pragma once
#include "LightUi.h"
#include "light/LightManager.h"

namespace dj
{
/** Gruppen, Presets, Phaser, Executoren und die Cueliste des gewählten Executors. */
class LightShowPage : public juce::Component, private juce::ChangeListener, private juce::TableListBoxModel
{
public:
    std::function<void (int)> onEditPhaser;
    LightShowPage (ControlRegistry&, LightManager&);
    ~LightShowPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Tile;
    struct Strip;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void refresh();
    void showExecutor (int);
    void showCue (bool force = false);
    void storeCue();
    void storeExecutor();
    void report (const juce::Result&);
    void rename (const juce::String& old, std::function<void (const juce::String&)>);
    enum class Pool { group, preset, phaser };
    void openMenu (Pool, int index);
    int selectedCue() const;

    int getNumRows() override;
    void paintRowBackground (juce::Graphics&, int row, int, int, bool selected) override;
    void paintCell (juce::Graphics&, int row, int column, int, int, bool) override;
    void selectedRowsChanged (int) override { showCue (true); }
    void cellDoubleClicked (int row, int, const juce::MouseEvent&) override { light.goTo (executor, row); }

    ControlRegistry& registry;
    LightManager& light;
    ControlRegistry::Subscription storing;
    std::vector<std::unique_ptr<Tile>> groups, presets, phasers;
    std::vector<std::unique_ptr<Strip>> strips;
    juce::TableListBox cues;
    juce::TextEditor executorName, offFade, cueName, fade, follow;
    juce::ToggleButton loop { "Wiederholen" };
    juce::TextButton replace { "Ersetzen" }, merge { T8 ("Ergänzen") }, load { "In die Hand" }, up { "Hoch" }, down { "Runter" }, remove { T8 ("Löschen") }, clearExecutor { "Abspieler leeren" };
    juce::Label message;
    juce::Rectangle<int> groupTitle, presetTitle, phaserTitle, cueTitle, executorLabels, cueLabels;
    juce::ScopedMessageBox question;
    std::unique_ptr<juce::AlertWindow> nameWindow;
    int executor = 0;
};
}
