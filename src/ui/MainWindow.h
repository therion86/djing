#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "core/ControlRegistry.h"
#include "audio/AudioServices.h"
#include "settings/SettingsManager.h"

namespace dj
{
class MainWindow : public juce::DocumentWindow
{
public:
    MainWindow (ControlRegistry&, SettingsManager&, AudioServices&);
    void showMessage (const juce::String&);
    ~MainWindow() override;
    void closeButtonPressed() override;
    void moved() override;
    void resized() override;

private:
    void setKiosk (bool);
    void rememberBounds();

    SettingsManager& settings;
    bool kiosk = false, ready = false;
    std::vector<ControlRegistry::Subscription> subscriptions;
};
}
