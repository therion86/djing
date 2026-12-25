#pragma once
#include "BoundControls.h"
#include "core/Text.h"
#include "audio/AudioServices.h"
#include "VideoFitView.h"
#include "video/VideoManager.h"

namespace dj
{
/** Aussehen einer Ebene; level 0 = Songvideo mit Übergang und automatischem Wechsel. Größe steht nach dem Erzeugen fest. */
class LayerInspector : public juce::Component
{
public:
    LayerInspector (ControlRegistry&, int level);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    BoundSlider& knob (const char* what, const char* label);
    ControlRegistry& registry;
    const int level;
    std::vector<std::unique_ptr<BoundSlider>> knobs;
    std::unique_ptr<BoundChoice> blend, effect, mask, side, transition, autoswitch;
    std::unique_ptr<BoundButton> fill, invert, next;
    juce::TextButton reset { T8 ("Zurücksetzen") };
};

/** Schleife, Tempo und Ausschnitt eines Clips der Matrix. */
class ClipEditor : public juce::Component
{
public:
    ClipEditor (VideoManager&, int layer, int column);
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void apply();
    VideoManager& video;
    const int layer, column;
    double duration = 0.0;
    juce::ToggleButton loop { "Schleife" };
    juce::ComboBox beats;
    juce::Slider speed, in, out;
};

/** Zuordnung der Videos zu einem Track mit Einsatzpunkt, Tempo und Ausschnitt; vergleicht Song und Video in Bild und Ton. */
class SongVideoEditor : public juce::Component, private juce::ListBoxModel, private juce::ChangeListener
{
public:
    SongVideoEditor (AudioServices&, std::int64_t track);
    ~SongVideoEditor() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void addFiles (const juce::Array<juce::File>&);
private:
    int getNumRows() override { return (int) videos.size(); }
    void paintListBoxItem (int, juce::Graphics&, int w, int h, bool selected) override;
    void selectedRowsChanged (int) override { showSelected(); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override { showSelected(); }     // Vergleich fertig
    /** Gewähltes Video mit allem, was Djing selbst herausgefunden hat. */
    SongVideo resolved (const SongVideo&);
    void changeSelected (const SongVideo&, bool finished);
    void showSelected();
    void save();
    void updateMode();
    void chooseOffset();
    void move (int by);

    AudioServices& audio;
    const std::int64_t track;
    std::vector<SongVideo> videos;
    juce::ComboBox mode;
    juce::ListBox list { {}, this };
    juce::TextButton add { T8 ("Hinzufügen ...") }, remove { "Entfernen" }, up { "Nach oben" }, down { "Nach unten" }, position { "Aus dem Deck ..." };
    juce::Slider offset, speed, start, end;
    VideoFitView fit;
    juce::ToggleButton loop { "Video wiederholen, solange der Song dauert" };
    std::unique_ptr<juce::FileChooser> chooser;
};
void showSongVideoEditor (AudioServices&, std::int64_t track, juce::Component* parent);
}
