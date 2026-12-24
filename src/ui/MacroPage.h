#pragma once
#include "LightUi.h"
#include "light/LightManager.h"

namespace dj
{
/** Macros: mehrere Funktionen nacheinander, auf Wunsch mit Pausen. */
class MacroPage : public juce::Component, private juce::ChangeListener
{
public:
    MacroPage (ControlRegistry&, LightManager&);
    ~MacroPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void show (int macro);
    void addStep (const juce::String& control);

private:
    struct Pool : juce::ListBoxModel
    {
        explicit Pool (MacroPage& p) : page (p) {}
        int getNumRows() override { return numLightMacros; }
        void paintListBoxItem (int, juce::Graphics&, int w, int h, bool selected) override;
        void selectedRowsChanged (int row) override { if (row >= 0 && row != page.index) page.show (row); }
        MacroPage& page;
    };
    struct Steps : juce::ListBoxModel
    {
        explicit Steps (MacroPage& p) : page (p) {}
        int getNumRows() override { return (int) page.shown.steps.size(); }
        void paintListBoxItem (int, juce::Graphics&, int w, int h, bool selected) override;
        void selectedRowsChanged (int) override { if (! page.filling) page.showStep(); }
        void deleteKeyPressed (int) override { page.remove.triggerClick(); }
        MacroPage& page;
    };
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void change (const std::function<void (light::Macro&)>&, int select = -1);
    void showStep();
    juce::String valueText (const light::MacroStep&) const;

    ControlRegistry& registry;
    LightManager& light;
    int index = 0;
    light::Macro shown;
    bool filling = false;
    Pool poolModel { *this };
    Steps stepModel { *this };
    juce::ListBox list { {}, &poolModel }, steps { {}, &stepModel };
    std::unique_ptr<BoundButton> start;
    juce::TextEditor name, wait;
    juce::TextButton add { "+ Schritt ..." }, up { "Hoch" }, down { "Runter" }, remove { T8 ("Löschen") }, erase { "Macro leeren" };
    juce::ComboBox state;
    juce::Slider value;
    juce::Rectangle<int> stepTitle, hint;
    std::vector<std::pair<juce::Component*, const char*>> captions;
    juce::ScopedMessageBox question;
};
}
