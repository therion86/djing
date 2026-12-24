#pragma once
#include "LightUi.h"
#include "audio/AudioServices.h"
#include "light/SongLight.h"

namespace dj
{
/** Lichteinsätze zu einem Song: Wann startet welcher Cue? */
class SongLightEditor : public juce::Component, private juce::ListBoxModel
{
public:
    SongLightEditor (AudioServices&, std::int64_t track);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    int getNumRows() override { return (int) lights.size(); }
    void paintListBoxItem (int, juce::Graphics&, int w, int h, bool selected) override;
    void selectedRowsChanged (int) override { showSelected(); }
    void showSelected();
    void store();                               // sortiert, speichert und behält die Auswahl
    void choosePosition();
    double deckPosition() const;                // Sekunden oder -1, wenn der Song auf keinem Deck liegt

    AudioServices& audio;
    const std::int64_t track;
    std::vector<SongLight> lights;
    juce::ListBox list { {}, this };
    juce::TextButton add { T8 ("Einsatz hinzufügen") }, remove { "Entfernen" }, position { "Aus dem Deck ..." };
    juce::Slider offset;
    juce::ComboBox executor, cue;
};
void showSongLightEditor (AudioServices&, std::int64_t track, juce::Component* parent);
}
