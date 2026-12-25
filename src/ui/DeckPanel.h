#pragma once
#include "BoundControls.h"
#include "WaveformView.h"
#include "audio/AudioServices.h"

namespace dj
{
class DeckPanel : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget
{
public:
    DeckPanel (ControlRegistry&, AudioServices&, int deckIndex);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return hasEngine(); }
    void fileDragEnter (const juce::StringArray&, int, int) override { setDropHighlight (true); }
    void fileDragExit (const juce::StringArray&) override            { setDropHighlight (false); }
    void filesDropped (const juce::StringArray&, int, int) override;
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragEnter (const SourceDetails&) override { setDropHighlight (true); }
    void itemDragExit (const SourceDetails&) override  { setDropHighlight (false); }
    void itemDropped (const SourceDetails&) override;

    /** Holt Track und Position; wird einmal pro Bildaufbau aufgerufen. */
    void update();
    /** Die laufende Wellenform steht in der parallelen Ansicht; hier bleibt die Übersicht des ganzen Songs. */
    void setParallel (bool);

private:
    BoundButton& addButton (std::vector<std::unique_ptr<BoundButton>>& row, const juce::String& id, const juce::String& text);

    bool hasEngine() const { return deck < AudioEngine::numDecks; }
    void setDropHighlight (bool);
    void chooseFile();
    void openGridEditor();
    void updateHotCues();

    ControlRegistry& registry;
    AudioServices& audio;
    const int deck;
    const juce::Colour colour;
    juce::Rectangle<int> header, bpmArea;
    std::unique_ptr<WaveformView> waveform;
    std::unique_ptr<OverviewView> overview;
    std::shared_ptr<Track> track;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::String elapsed { "--:--" }, remaining { "--:--" }, title, artist, bpmText { "---.--" }, pitchText { "+0.0%" }, key { "--" };
    juce::Image cover;
    bool isMaster = false, parallel = false;
    bool dropHighlight = false;
    std::vector<std::unique_ptr<BoundButton>> transport, loops, hotCues;
    BoundSlider pitch;
    BoundButton bendDown, bendUp, range;
    juce::TextButton grid { "GRID" };
    BoundButton *loopButton = nullptr, *titleButton = nullptr;
    std::vector<ControlRegistry::Subscription> subscriptions;
    juce::VBlankAttachment vblank { this, [this] { update(); } };
};
}
