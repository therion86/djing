#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "audio/AudioServices.h"
#include "library/MusicLibrary.h"
#include "settings/SettingsManager.h"

namespace dj
{
/** Musikbibliothek: Suche, Listen, Playlists. Zeilen lassen sich auf Decks und Playlists ziehen. */
class LibraryPanel : public juce::Component, public juce::FileDragAndDropTarget, private juce::TableListBoxModel, private juce::ChangeListener, private juce::Timer
{
public:
    LibraryPanel (ControlRegistry&, AudioServices&, SettingsManager&);
    ~LibraryPanel() override;
    void focusSearch() { search.grabKeyboardFocus(); search.selectAll(); }
    /** Lädt den gewählten Song. Ein laufendes Deck bleibt, wie es ist. */
    void loadSelected (int deck);
    void refresh();

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { setHover (-1, 0, false); }
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override { setDropRow (-1); }
    void filesDropped (const juce::StringArray&, int, int) override;

private:
    using View = MusicLibrary::View;
    using Ids = std::vector<std::int64_t>;
    struct Sidebar;

    int getNumRows() override { return (int) rows.size(); }
    void paintRowBackground (juce::Graphics&, int row, int w, int h, bool selected) override;
    void paintCell (juce::Graphics&, int row, int column, int w, int h, bool selected) override;
    void cellClicked (int row, int column, const juce::MouseEvent&) override;
    void cellDoubleClicked (int row, int column, const juce::MouseEvent&) override;
    void sortOrderChanged (int column, bool forwards) override;
    void selectedRowsChanged (int) override;
    void returnKeyPressed (int row) override { loadToFreeDeck (row); }
    void deleteKeyPressed (int) override;
    juce::var getDragSourceDescription (const juce::SparseSet<int>&) override;
    juce::String getCellTooltip (int row, int column) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override { stopTimer(); refresh(); }

    juce::String cellText (const LibraryTrack&, MusicLibrary::Column) const;
    void setDropRow (int row) { if (std::exchange (dropRow, row) != row) table.repaint(); }
    /** Steht die Maus auf der Lupe am rechten Rand von Titel oder Interpret? */
    bool isOnLens (int row, int column, const juce::MouseEvent&) const;
    juce::String lensText (int row, int column) const;
    void setHover (int row, int column, bool onLens);
    void show (View, std::int64_t playlist = 0);
    void loadToFreeDeck (int row);
    void load (int deck, std::int64_t id);
    Ids selection() const;
    void showTrackMenu();
    void showImportMenu();
    void chooseFolder (const juce::String& title, std::function<void (juce::File)>);
    void editNotes (std::int64_t);
    void askName (const juce::String& title, const juce::String& current, std::function<void (juce::String)>);
    void confirmRemove (Ids);

    ControlRegistry& registry;
    AudioServices& audio;
    MusicLibrary& library;
    SettingsManager& settings;
    View view = View::all;
    std::int64_t playlist = 0;
    int sortColumn = (int) MusicLibrary::Column::title;
    bool sortForwards = true, updating = false;
    Ids rows;
    juce::TextEditor search;
    juce::TextButton importButton { "Importieren ..." };
    juce::Label status;
    juce::TableListBox table { {}, this };
    std::unique_ptr<Sidebar> sidebar;
    juce::Image cover;
    std::int64_t coverId = 0;
    juce::Rectangle<int> coverArea;
    std::unique_ptr<juce::FileChooser> chooser;
    double scrollPosition = 0.0;
    int dropRow = -1;                   // Zeile, der gezogene Videos zugeordnet würden
    int hoverRow = -1, hoverColumn = 0;
    bool hoverLens = false;
    std::vector<ControlRegistry::Subscription> subscriptions;
};
}
