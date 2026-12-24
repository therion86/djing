#pragma once
#include "BoundControls.h"
#include "controllers/ControllerManager.h"
#include "core/Text.h"

namespace dj
{
/** Angeschlossene Controller und Editor für ihre Zuordnungen. */
class ControllerPage : public juce::Component, private juce::TableListBoxModel, private juce::ChangeListener, private juce::Timer
{
public:
    ControllerPage (ControlRegistry&, ControllerManager&);
    ~ControllerPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    int getNumRows() override { return (int) bindings.size(); }
    void paintRowBackground (juce::Graphics&, int row, int w, int h, bool selected) override;
    void paintCell (juce::Graphics&, int row, int column, int w, int h, bool selected) override;
    void selectedRowsChanged (int row) override { showBinding (row); }
    void deleteKeyPressed (int) override { removeSelected(); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override;

    void refresh();
    void showBinding (int row);
    void edit (const std::function<void (Binding&)>&);
    void removeSelected();
    juce::PopupMenu functionMenu (std::function<void (juce::String)>) const;
    juce::String device() const;

    ControlRegistry& registry;
    ControllerManager& manager;
    std::vector<ControllerManager::DeviceInfo> devices;
    juce::String current;
    Bindings bindings;
    int selected = -1;
    bool updating = false;

    juce::ComboBox deviceBox, mode, action, code;
    juce::TextButton learnNew { "Neu anlernen ..." }, importButton { "Importieren" }, exportButton { "Exportieren" }, reset { "Vorgabe" };
    juce::TextButton target, relearn { "Neu anlernen" }, remove { T8 ("Löschen") };
    juce::ToggleButton shift { "nur mit Shift" }, invert { "umgekehrt" }, takeover { "Soft Takeover" }, motor { "Motorfader" }, feedback { "LED" };
    juce::Slider sensitivity, amount, ledOn, ledOff;
    juce::Label status, note, signal, sensitivityLabel, ledLabel;
    juce::TableListBox table { {}, this };
    std::unique_ptr<juce::FileChooser> chooser;
};
}
