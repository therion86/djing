#pragma once
#include "BoundControls.h"
#include "light/LightManager.h"

namespace dj
{
/** Licht: steuern und patchen, Lampenbibliothek, Verbindung zum Node. */
class LightView : public juce::Component, private juce::Timer
{
public:
    LightView (ControlRegistry&, LightManager&);
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    void showTab (int index) { tabs.setCurrentTabIndex (index); }

private:
    void timerCallback() override;
    ControlRegistry& registry;
    LightManager& light;
    BoundButton output, blackout, strobe;
    BoundSlider master;
    juce::Label status;
    juce::TabbedComponent tabs { juce::TabbedButtonBar::TabsAtTop };
    juce::TooltipWindow tooltips { this, 500 };
};

/** Eigenes Fenster neben dem Hauptfenster. Schließen schaltet ui.show.light aus. */
void showLightWindow (ControlRegistry&, LightManager&, juce::Component* parent);
void closeLightWindow();
}
