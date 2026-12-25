#pragma once
#include "CurveEditor.h"
#include "LightUi.h"
#include "light/LightManager.h"

namespace dj
{
/** Phaser bearbeiten, mit Vorschau, dazu der Takt des Lichts. */
class PhaserPage : public juce::Component, private juce::ListBoxModel, private juce::ChangeListener, private juce::Timer
{
public:
    PhaserPage (ControlRegistry&, LightManager&);
    ~PhaserPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void show (int phaser);

private:
    struct Preview;
    struct ValueRow;
    int getNumRows() override { return numLightPhasers; }
    void paintListBoxItem (int, juce::Graphics&, int w, int h, bool selected) override;
    void selectedRowsChanged (int row) override { if (row >= 0 && row != index) show (row); }
    void listBoxItemDoubleClicked (int, const juce::MouseEvent&) override { toggle.triggerClick(); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void change (const std::function<void (light::Phaser&)>&, bool final = true);
    void fill();                                // Bedienelemente nach dem Phaser stellen
    void fillStep();

    ControlRegistry& registry;
    LightManager& light;
    int index = 0, step = 0;
    light::Phaser shown;                        // Stand der Anzeige
    BoundButton follow, tap, songs;
    BoundSlider bpm, soundGain, soundFall;
    BoundChoice speed;
    juce::ListBox list { {}, this };
    juce::TextButton toggle { "AN / AUS" }, copy { "Kopieren" }, original { "Vorgabe" }, erase { "Leeren" }, addStep { "+" }, removeStep { T8 ("–") }, take { T8 ("Handwerte übernehmen") };
    juce::OwnedArray<juce::TextButton> stepButtons;
    std::unique_ptr<Preview> preview;
    CurveEditor editor;
    juce::TextEditor name;
    juce::ComboBox drive, beats, direction, curve, addValue;
    juce::Slider spread, groups, blocks, wings, size, width, transition;
    juce::ToggleButton solo { "Eine nach der anderen" }, relative { "Pan/Tilt um die aktuelle Position" };
    juce::OwnedArray<ValueRow> values;
    juce::Component valueList;
    juce::Viewport viewport;
    juce::Label message;
    juce::Rectangle<int> stepTitle, valueTitle, bpmArea, levelArea;
    std::vector<std::pair<juce::Component*, const char*>> captions;
    juce::ScopedMessageBox question;
    bool filling = false;
};
}
