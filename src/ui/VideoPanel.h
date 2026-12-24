#pragma once
#include "BoundControls.h"
#include "audio/AudioServices.h"
#include "video/VideoManager.h"

namespace dj
{
/** Video-Sektion: Songvideos der Decks, Clip-Matrix mit drei Layern, Vorschau, Live-Bild und Video-Mixer. */
class VideoPanel : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget, private juce::ChangeListener, private juce::Timer
{
public:
    VideoPanel (ControlRegistry&, AudioServices&);
    ~VideoPanel() override;
    void update();
    bool alwaysActive = false;      // Selbsttest: auch ohne sichtbares Fenster rechnen

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override;
    void fileDragMove (const juce::StringArray&, int x, int y) override { setHover (cellAt ({ x, y })); }
    void fileDragExit (const juce::StringArray&) override               { setHover ({}); }
    void filesDropped (const juce::StringArray&, int x, int y) override;
    bool isInterestedInDragSource (const SourceDetails& d) override     { return d.description.toString().startsWith ("clip:"); }
    void itemDragMove (const SourceDetails& d) override                 { setHover (cellAt (d.localPosition)); }
    void itemDragExit (const SourceDetails&) override                   { setHover ({}); }
    void itemDropped (const SourceDetails&) override;

    /** row -1 = nichts, 0 = Songzeile (Decks A-D, dann Ersatzbild), 1-3 = Clip-Layer */
    struct Cell { int row = -1, column = 0; bool operator== (const Cell&) const = default; };
    Cell cellAt (juce::Point<int>) const;
    juce::Rectangle<int> cellBounds (Cell) const;

private:
    void timerCallback() override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); }
    void setHover (Cell c) { if (! (hover == c)) { hover = c; repaint(); } }
    void paintCell (juce::Graphics&, Cell);
    void showMenu (Cell);
    void chooseFiles (Cell);
    void putFiles (Cell, const juce::Array<juce::File>&);
    juce::File fileOf (Cell) const;
    void showInspector (int level);
    void showStrobeMenu();

    ControlRegistry& registry;
    AudioServices& audio;
    VideoManager& video;
    struct Row { juce::TextButton name; std::unique_ptr<BoundSlider> opacity; std::unique_ptr<BoundButton> clear; };
    std::array<Row, (size_t) numVideoLayers + 1> rows;
    juce::TextButton map { "MAP" };
    BoundButton output, titles, autofade, sync, quantize, link, strobe, blackout;
    BoundSlider crossfader, master;
    juce::Rectangle<int> matrix, previewArea, liveArea;
    VideoEngine::Status status;
    Cell hover, pressed;
    bool dragging = false;
    std::unique_ptr<juce::FileChooser> chooser;
};
}
