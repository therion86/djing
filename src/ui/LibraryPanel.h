#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "audio/AudioServices.h"
#include "library/MusicLibrary.h"
#include "settings/SettingsManager.h"

namespace dj
{
/** Musikbibliothek: Suche, Listen, Playlists, Historie je Abend. Zeilen lassen sich auf Decks und Playlists ziehen,
    in einer Playlist auch umsortieren. */
class LibraryPanel : public juce::Component, public juce::FileDragAndDropTarget, public juce::DragAndDropTarget, private juce::TableListBoxModel, public juce::KeyListener, private juce::ChangeListener, private juce::Timer
{
public:
    LibraryPanel (ControlRegistry&, AudioServices&, SettingsManager&);
    ~LibraryPanel() override;
    void focusSearch() { search.grabKeyboardFocus(); search.selectAll(); }
    /** Lädt den gewählten Song. Ein laufendes Deck bleibt, wie es ist. */
    void loadSelected (int deck);
    void refresh();
    /** Bekommt belegte Tasten vor der Liste, sonst nähme deren "Alles auswählen" Strg+A weg. true = verbraucht. */
    std::function<bool (const juce::KeyPress&)> onKey;

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent& e) override { if (e.eventComponent != this) finishEdit (true); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override { finishEdit (true); }
    void mouseExit (const juce::MouseEvent&) override { setHover (-1, 0, false); }
    bool keyPressed (const juce::KeyPress&) override;
    bool isInterestedInFileDrag (const juce::StringArray&) override { return true; }
    void fileDragMove (const juce::StringArray&, int x, int y) override;
    void fileDragExit (const juce::StringArray&) override { setDropRow (-1); }
    void filesDropped (const juce::StringArray&, int, int) override;
    bool isInterestedInDragSource (const SourceDetails&) override;
    void itemDragMove (const SourceDetails&) override;
    void itemDragExit (const SourceDetails&) override { setInsertRow (-1); }
    void itemDropped (const SourceDetails&) override;

private:
    using View = MusicLibrary::View;
    using Ids = std::vector<std::int64_t>;
    struct Sidebar;

    bool keyPressed (const juce::KeyPress& k, juce::Component*) override { return k == juce::KeyPress ('a', juce::ModifierKeys::ctrlModifier, 0) && onKey != nullptr && onKey (k); }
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
    void setInsertRow (int row) { if (std::exchange (insertRow, row) != row) repaint(); }
    /** Speichert eine Playlist oder einen Abend als Text, eine Zeile je Track. */
    void exportText (View, std::int64_t listId, const juce::String& name);
    void exportPlaylist (std::int64_t list, const juce::String& name, MusicLibrary::ExportKind);
    /** Zeigt vorher, was da ist und was kopiert würde. */
    void importPlaylist (const juce::File&);
    void importPlaylistFolder (const juce::File&);
    void confirmImport (std::shared_ptr<MusicLibrary::ImportPlan>);
    void showReport (const juce::String& title, const juce::String& text, const MusicLibrary::TransferReport&);
    juce::File importFolder() const;
    juce::File importVideoFolder() const;
    /** Zuletzt benutzter Ordner, sonst ein angesteckter Stick. */
    juce::File transferFolder() const;
    juce::String listName() const;
    bool isOrdered() const { return view == View::history || view == View::playlist; }
    void setDropRow (int row) { if (std::exchange (dropRow, row) != row) table.repaint(); }
    /** Steht die Maus auf der Lupe am rechten Rand von Titel oder Interpret? */
    bool isOnLens (int row, int column, const juce::MouseEvent&) const;
    juce::String lensText (int row, int column) const;
    void setHover (int row, int column, bool onLens);
    void show (View, std::int64_t playlist = 0);
    void loadToFreeDeck (int row);
    void load (int deck, std::int64_t id);
    Ids selection() const;
    void showTrackMenu (int column);
    void showImportMenu();
    void chooseFolder (const juce::String& title, std::function<void (juce::File)>, juce::File start = {});
    void editNotes (std::int64_t);
    void editTags (std::int64_t);
    /** Titel, Interpret, Album oder Genre direkt in der Zelle ändern. Eingabe oder ein Klick daneben speichert, Esc verwirft. */
    void editCell (std::int64_t id, int column);
    void finishEdit (bool save);
    void placeEditor();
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
    juce::TextButton importButton { "Importieren ..." }, exportButton { "Als TXT ..." };
    std::unordered_map<std::int64_t, int> positions;            // Stelle in der gezeigten Playlist oder Historie
    std::unordered_map<std::int64_t, std::int64_t> playTimes;   // Uhrzeiten des gezeigten Abends
    juce::Label status;
    juce::TableListBox table { {}, this };
    std::unique_ptr<Sidebar> sidebar;
    std::unique_ptr<juce::TextEditor> cellEditor;
    std::int64_t editedId = 0;
    int editedColumn = 0;
    juce::Image cover;
    std::int64_t coverId = 0;
    juce::Rectangle<int> coverArea;
    std::unique_ptr<juce::FileChooser> chooser;
    double scrollPosition = 0.0;
    int dropRow = -1;                   // Zeile, der gezogene Videos zugeordnet würden
    int insertRow = -1;                 // Stelle in der Playlist, an die gezogene Tracks kämen
    int hoverRow = -1, hoverColumn = 0;
    bool hoverLens = false;
    std::vector<ControlRegistry::Subscription> subscriptions;
};
}
