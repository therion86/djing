#pragma once
#include "BoundControls.h"
#include "audio/AudioServices.h"
#include "settings/SettingsManager.h"

namespace dj
{
class SettingsView : public juce::Component
{
public:
    SettingsView (ControlRegistry&, AudioServices&, SettingsManager&);
    void paint (juce::Graphics&) override;
    void resized() override;
    void showTab (int index) { tabs.setCurrentTabIndex (index); }

private:
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
};
}
