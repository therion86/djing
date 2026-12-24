#pragma once
#include "LightUi.h"
#include "light/LightManager.h"

namespace dj
{
/** Layouts: Lampen, Tasten, Fader, Bilder und Text frei auf einer Fläche. Bedienen und Bearbeiten sind getrennt. */
class LayoutPage : public juce::Component, private juce::ChangeListener
{
public:
    LayoutPage (ControlRegistry&, LightManager&);
    ~LayoutPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override { refresh(); }
    void parentHierarchyChanged() override { refresh(); }
    /** Neues Bild auf die Fläche oder auf die gewählten Tasten. */
    void addImage (const juce::File&);
    void addControl (const juce::String& id);

private:
    struct Canvas;
    struct Button;
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void refresh();
    void setEditing (bool);
    void change (const std::function<void (light::Layout&)>&);
    void changeItems (const std::function<void (light::LayoutItem&)>&);
    void undo();
    void removeItems();
    void showItem();                            // Eigenschaften des gewählten Elements
    void openArrange();
    void openColours();
    void openImage();
    void order (bool front);
    juce::Image imageOf (const juce::String& name);

    ControlRegistry& registry;
    LightManager& light;
    std::vector<std::unique_ptr<BoundButton>> slots;
    juce::TextButton edit { "BEARBEITEN" }, lamps { "+ Lampen" }, control { "+ Taste ..." }, addPicture { "+ Bild ..." }, addText { "+ Text" }, arrangement { "Anordnen ..." }, undoButton { T8 ("Rückgängig") }, remove { T8 ("Löschen") };
    juce::TextEditor name, label, width, height;
    juce::TextButton colour { "Farbe ..." }, image { "Bild ..." }, front { "Nach vorn" }, back { "Nach hinten" };
    juce::Label message;
    std::unique_ptr<Canvas> canvas;
    std::vector<int> selection;                 // Elemente beim Bearbeiten
    std::vector<light::Layout> history;
    std::map<juce::String, juce::Image> images;
    std::unique_ptr<juce::FileChooser> chooser;
    std::vector<std::pair<juce::Component*, const char*>> captions;
    ControlRegistry::Subscription storing, master, blackout;
    int layout = 0;
    bool editing = false;
};
}
