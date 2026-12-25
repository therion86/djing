#pragma once
#include "BoundControls.h"
#include "KeyMap.h"
#include "light/LightManager.h"

namespace dj
{
/** Licht: steuern und patchen, Show, Lampenbibliothek, Verbindung zum Node. */
class LightView : public juce::Component, private juce::Timer
{
public:
    LightView (ControlRegistry&, LightManager&, SettingsManager&);
    ~LightView() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void showTab (int index) { tabs.setCurrentTabIndex (index); }

private:
    void timerCallback() override;
    ControlRegistry& registry;
    LightManager& light;
    KeyMap keys;
    BoundButton output, blackout, strobe;
    BoundSlider master;
    BoundButton store, clear;
    BoundChoice kind;
    juce::Label status, hint;
    juce::String message;
    juce::uint32 messageUntil = 0;
    juce::ScopedMessageBox question;
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    juce::TooltipWindow tooltips { this, 500 };
};

/** Eigenes Fenster neben dem Hauptfenster. Schließen schaltet ui.show.light aus. */
void showLightWindow (ControlRegistry&, LightManager&, SettingsManager&, juce::Component* parent);
void closeLightWindow();
}
