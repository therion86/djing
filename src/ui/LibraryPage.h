#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "library/MusicLibrary.h"

namespace dj
{
/** Überwachte Musikordner und Ergebnis des letzten Abgleichs. */
class LibraryPage : public juce::Component, public juce::FileDragAndDropTarget, private juce::ListBoxModel, private juce::ChangeListener
{
public:
    explicit LibraryPage (MusicLibrary&);
    ~LibraryPage() override { library.removeChangeListener (this); }
    void paint (juce::Graphics&) override;
    void resized() override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    int getNumRows() override { return (int) library.getFolders().size(); }
    void paintListBoxItem (int, juce::Graphics&, int w, int h, bool selected) override;
    void selectedRowsChanged (int) override { refresh(); }
    void deleteKeyPressed (int) override { removeSelected(); }
    void changeListenerCallback (juce::ChangeBroadcaster*) override { list.updateContent(); refresh(); }
    void refresh();
    void addFolder (const juce::File&);
    void removeSelected();

    MusicLibrary& library;
    juce::ListBox list { {}, this };
    juce::TextButton add, remove { "Entfernen" }, check;
    juce::String error;
    std::unique_ptr<juce::FileChooser> chooser;
};
}
