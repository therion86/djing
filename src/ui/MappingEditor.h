#pragma once
#include "BoundControls.h"
#include "core/Text.h"
#include "video/VideoManager.h"

namespace dj
{
/**
    Projektionsmapping einrichten: Ausgänge, Flächen und Masken direkt mit der Maus bearbeiten.
    Der Hintergrund ist das tatsächlich gerechnete Bild des Ausgangs.
*/
class MappingEditor : public juce::Component, private juce::ListBoxModel, private juce::ChangeListener, private juce::Timer
{
public:
    enum class Tool { corners, warp, crop };

    MappingEditor (ControlRegistry&, VideoManager&);
    ~MappingEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    /** Zeichenfläche; Punkte in 0..1 des Ausgangs, bei Tool::crop des Videobilds. */
    struct Canvas : juce::Component
    {
        explicit Canvas (MappingEditor& e) : editor (e) { setWantsKeyboardFocus (true); }
        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent&) override;
        void mouseUp (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        bool keyPressed (const juce::KeyPress& k) override { return editor.keyPressed (k); }
        juce::Rectangle<float> picture() const;
        juce::Point<float> toScreen (MapPoint p) const   { const auto r = picture(); return { r.getX() + p.x * r.getWidth(), r.getY() + p.y * r.getHeight() }; }
        MapPoint fromScreen (juce::Point<float> p) const { const auto r = picture(); return { (p.x - r.getX()) / r.getWidth(), (p.y - r.getY()) / r.getHeight() }; }
        MappingEditor& editor;
    };
    Canvas canvas { *this };

    // Von Zeichenfläche und Selbsttest benutzt
    void selectOutput (int);
    void selectItem (int row);
    void setTool (Tool);
    void addSlice();
    void addMask();
    void setGrid (int columns, int rows);
    void undo();
    void redo();
    int getOutput() const { return output; }

private:
    int getNumRows() override;
    void paintListBoxItem (int, juce::Graphics&, int w, int h, bool selected) override;
    void listBoxItemClicked (int, const juce::MouseEvent&) override;
    void selectedRowsChanged (int) override;
    void deleteKeyPressed (int) override { removeItem(); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;

    const MappingScreen& screen() const { return video.getMapping().screens[(size_t) output]; }
    int sliceCount() const { return juce::jmax (1, (int) screen().slices.size()); }     // ohne Flächen: "Ganzes Bild"
    int selectedSlice() const { return item < sliceCount() ? item : -1; }
    int selectedMask() const  { return item < sliceCount() ? -1 : item - sliceCount(); }
    MappingSlice slice() const;
    float canvasAspect() const { const auto s = video.getSize(); return (float) s.x / (float) s.y; }
    float outputAspect() const { const auto s = video.getOutputSize (output); return (float) s.x / (float) s.y; }

    void edit (const std::function<void (Mapping&)>&);          // mit Rückgängig; während einer Mausgeste ein einziger Schritt
    void editSlice (const std::function<void (MappingSlice&)>&);
    void editMask (const std::function<void (MappingMask&)>&);
    void beginGesture() { gesture = true; gestureStored = false; }
    void endGesture()   { gesture = false; }
    std::vector<MapPoint> handles() const;
    void moveHandle (int index, MapPoint);
    int handleAt (juce::Point<float>) const;
    MapPoint snapped (MapPoint, bool free) const;
    void removeItem();
    void duplicateItem();
    void moveItem (int by);
    void askName (const juce::String& title, const juce::String& value, std::function<void (const juce::String&)>);
    void showMenu();
    void fillMonitors();
    void refresh();
    juce::Slider& slider (std::vector<std::unique_ptr<juce::Slider>>&, const char* name, double min, double max, double centre, const char* suffix, std::function<void (double)>);

    ControlRegistry& registry;
    VideoManager& video;
    int output = 0, item = 0, activeHandle = -1;
    Tool tool = Tool::corners;
    bool gesture = false, gestureStored = false, refreshing = false;
    std::vector<Mapping> undoList, redoList;
    MapPoint dragStart;
    Mapping dragMapping;
    bool draggingAll = false;
    VideoEngine::Status status;
    std::vector<MonitorInfo> monitors;
    std::vector<DisplayMode> modes;

    juce::ComboBox outputs, monitor, resolution, hertz, preset, gridColumns, gridRows, turns, maskMode;
    juce::TextButton addOutput { "+" }, removeOutput { T8 ("–") }, savePresetButton { "Speichern ..." }, deletePresetButton { T8 ("Löschen") }, more { "Mehr ..." },
                     undoButton { T8 ("Rückgängig") }, cornersButton { "Ecken" }, warpButton { "Warping" }, cropButton { "Ausschnitt" },
                     addSliceButton { T8 ("+ Fläche") }, addMaskButton { "+ Maske" }, duplicateButton { "Kopie" }, removeButton { "Entfernen" }, upButton { "Nach oben" }, downButton { "Nach unten" }, resetButton { T8 ("Zurücksetzen") };
    juce::ToggleButton enabled { "Ausgang benutzen" }, smooth { "Kurven" }, flipX { "Waagerecht spiegeln" }, flipY { "Senkrecht spiegeln" };
    BoundChoice pattern;
    BoundButton out, blackout;
    juce::ListBox list { {}, this };
    std::vector<std::unique_ptr<juce::Slider>> sliceSliders, maskSliders;
    juce::Rectangle<int> properties;
    std::unique_ptr<juce::AlertWindow> dialog;
};

/** Öffnet den Editor in einem eigenen Fenster oder holt ihn nach vorn. Das Hauptfenster bleibt dabei bedienbar. */
void showMappingEditor (ControlRegistry&, VideoManager&, juce::Component* parent);
void closeMappingEditor();
}
