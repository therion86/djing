#include "LibraryPanel.h"
#include "Theme.h"
#include "SongLightEditor.h"
#include "VideoDialogs.h"
#include "video/VideoManager.h"
#include "audio/AudioDecoder.h"
#include "core/ControlCatalog.h"
#include "core/Musical.h"

namespace dj
{
using Column = MusicLibrary::Column;

static std::vector<std::int64_t> idsFrom (const juce::var& description)
{
    std::vector<std::int64_t> ids;
    for (auto& t : juce::StringArray::fromTokens (description.toString().fromFirstOccurrenceOf (":", false, false), ",", {}))
        ids.push_back (t.getLargeIntValue());
    return ids;
}

//==============================================================================
struct LibraryPanel::Sidebar : juce::ListBox, juce::ListBoxModel, juce::DragAndDropTarget
{
    struct Row { juce::String text; View view = View::all; std::int64_t playlist = 0; enum { list, title, add } kind = list; };

    explicit Sidebar (LibraryPanel& p) : owner (p)
    {
        setModel (this);
        setRowHeight (23);
        rebuild();
    }

    void rebuild()
    {
        const auto missing = owner.library.query (View::missing, 0, {}, (Column) 0, true).size();
        entries = { { "Alle Tracks", View::all }, { "Favoriten", View::favorites } };
        if (missing > 0)
            entries.push_back ({ "Fehlende Dateien (" + juce::String (missing) + ")", View::missing });
        entries.push_back ({ "PLAYLISTS", View::all, 0, Row::title });
        for (auto& p : owner.library.getPlaylists())
            entries.push_back ({ p.name, View::playlist, p.id });
        entries.push_back ({ "+ Neue Playlist", View::all, 0, Row::add });
        entries.push_back ({ "HISTORIE", View::all, 0, Row::title });
        for (auto& s : owner.library.getSessions())
            entries.push_back ({ s.name() + "  (" + juce::String (s.tracks) + ")", View::history, s.id });
        if (owner.library.getSessions().empty())
            entries.push_back ({ "Noch nichts gespielt", View::all, 0, Row::title });
        updateContent();
        repaint();
    }

    int getNumRows() override { return (int) entries.size(); }

    void paintListBoxItem (int i, juce::Graphics& g, int w, int h, bool) override
    {
        if (i >= (int) entries.size())
            return;
        const auto& r = entries[(size_t) i];
        const bool current = r.kind == Row::list && r.view == owner.view && r.playlist == owner.playlist;
        if (current || i == dropRow)
        {
            g.setColour (i == dropRow ? colours::accent.withAlpha (0.5f) : colours::raised);
            g.fillRect (0, 0, w, h);
        }
        g.setColour (r.kind == Row::list ? colours::text : colours::dimText);
        g.setFont (uiFont (r.kind == Row::title ? 11.0f : 14.0f, current || r.kind == Row::title));
        g.drawText (r.text, 8, 0, w - 10, h, juce::Justification::centredLeft, true);
    }

    void listBoxItemClicked (int i, const juce::MouseEvent& e) override
    {
        const auto r = entries[(size_t) i];
        if (r.kind == Row::add)
            return owner.askName ("Neue Playlist", {}, [this] (juce::String n) { owner.show (View::playlist, owner.library.createPlaylist (n)); });
        if (r.kind == Row::title)
            return;
        owner.show (r.view, r.playlist);
        if (e.mods.isPopupMenu() && r.view == View::history)
        {
            juce::PopupMenu m;
            m.addItem ("Als Textdatei speichern ...", [this, r] { owner.exportText (r.view, r.playlist, owner.listName()); });
            m.addItem (T8 ("Als Playlist übernehmen ..."), [this, r]
            {
                owner.askName ("Neue Playlist", owner.listName(), [this, r] (juce::String n) { owner.library.addToPlaylist (owner.library.createPlaylist (n), owner.library.query (r.view, r.playlist, {}, (Column) 0, true)); });
            });
            m.addSeparator();
            m.addItem (T8 ("Abend löschen ..."), [this, r]
            {
                const auto o = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle (T8 ("Abend löschen"))
                    .withMessage (T8 ("Historie vom ") + owner.listName() + T8 (" löschen? Die Tracks bleiben in der Bibliothek.")).withButton (T8 ("Löschen"), 1).withButton ("Abbrechen", 0).withAssociatedComponent (&owner);
                juce::AlertWindow::showAsync (o, [safe = SafePointer<LibraryPanel> (&owner), id = r.playlist] (int ok)
                {
                    if (ok != 1 || safe == nullptr) return;
                    safe->show (View::all);
                    safe->library.deleteSession (id);
                });
            });
            m.showMenuAsync ({});
        }
        if (e.mods.isPopupMenu() && r.view == View::playlist)
        {
            juce::PopupMenu m;
            m.addItem ("Exportieren (USB) ...", [this, r] { owner.exportPlaylist (r.playlist, r.text, MusicLibrary::ExportKind::songs); });
            m.addItem ("Exportieren mit Videos (USB) ...", [this, r] { owner.exportPlaylist (r.playlist, r.text, MusicLibrary::ExportKind::withVideos); });
            m.addItem ("Playlist exportieren (ohne Songs) ...", [this, r] { owner.exportPlaylist (r.playlist, r.text, MusicLibrary::ExportKind::list); });
            m.addItem ("Als Textdatei speichern ...", [this, r] { owner.exportText (r.view, r.playlist, r.text); });
            m.addSeparator();
            m.addItem ("Umbenennen ...", [this, r] { owner.askName ("Playlist umbenennen", r.text, [this, r] (juce::String n) { owner.library.renamePlaylist (r.playlist, n); }); });
            m.addItem (T8 ("Playlist löschen"), [this, r]
            {
                const auto o = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle (T8 ("Playlist löschen"))
                    .withMessage (T8 ("Playlist \"") + r.text + T8 ("\" löschen? Die Tracks bleiben in der Bibliothek.")).withButton (T8 ("Löschen"), 1).withButton ("Abbrechen", 0).withAssociatedComponent (&owner);
                juce::AlertWindow::showAsync (o, [safe = SafePointer<LibraryPanel> (&owner), id = r.playlist] (int ok)
                {
                    if (ok != 1 || safe == nullptr) return;
                    safe->show (View::all);
                    safe->library.deletePlaylist (id);
                });
            });
            m.showMenuAsync ({});
        }
    }

    int playlistAt (const SourceDetails& d) const
    {
        const int i = getRowContainingPosition (d.localPosition.x, d.localPosition.y);
        return i >= 0 && i < (int) entries.size() && (entries[(size_t) i].kind == Row::add || entries[(size_t) i].view != View::history) && entries[(size_t) i].kind != Row::title
               && (entries[(size_t) i].kind == Row::add || entries[(size_t) i].view == View::playlist || entries[(size_t) i].view == View::favorites) ? i : -1;
    }
    bool isInterestedInDragSource (const SourceDetails& d) override { return d.description.toString().startsWith ("tracks:"); }
    void itemDragMove (const SourceDetails& d) override { setDropRow (playlistAt (d)); }
    void itemDragExit (const SourceDetails&) override   { setDropRow (-1); }
    void itemDropped (const SourceDetails& d) override
    {
        const int i = playlistAt (d);
        setDropRow (-1);
        if (i < 0)
            return;
        const auto ids = idsFrom (d.description);
        const auto r = entries[(size_t) i];
        if (r.kind == Row::add)
            owner.askName ("Neue Playlist", {}, [this, ids] (juce::String n) { owner.library.addToPlaylist (owner.library.createPlaylist (n), ids); });
        else if (r.view == View::favorites)
            for (auto id : ids) owner.library.setFavorite (id, true);
        else
            owner.library.addToPlaylist (r.playlist, ids);
    }
    void setDropRow (int i) { if (i != dropRow) { dropRow = i; repaint(); } }

    LibraryPanel& owner;
    std::vector<Row> entries;
    int dropRow = -1;
};

/** Feld der Musikdatei zu einer Spalte, -1 = dort nicht änderbar. */
static int tagField (int column)
{
    switch ((Column) column)
    {
        case Column::title:  return tagfile::title;
        case Column::artist: return tagfile::artist;
        case Column::album:  return tagfile::album;
        case Column::genre:  return tagfile::genre;
        default:             return -1;
    }
}

static constexpr int lensWidth = 24;        // Klickfläche der Lupe in Titel und Interpret

//==============================================================================
LibraryPanel::LibraryPanel (ControlRegistry& r, AudioServices& a, SettingsManager& s) : registry (r), audio (a), library (a.library), settings (s)
{
    search.setTextToShowWhenEmpty ("Suche (Strg+F)", colours::dimText);
    search.onTextChange = [this] { refresh(); };
    search.onEscapeKey = [this] { search.clear(); refresh(); table.grabKeyboardFocus(); };
    search.onReturnKey = [this] { if (! rows.empty()) { table.selectRow (0); table.grabKeyboardFocus(); } };
    importButton.onClick = [this] { showImportMenu(); };
    importButton.setWantsKeyboardFocus (false);
    exportButton.onClick = [this] { exportText (view, playlist, listName()); };
    exportButton.setWantsKeyboardFocus (false);
    exportButton.setTooltip ("Speichert diese Liste als Textdatei: Interpret - Titel");
    addChildComponent (exportButton);
    status.setFont (uiFont (12.0f));
    status.setColour (juce::Label::textColourId, colours::dimText);
    status.setMinimumHorizontalScale (1.0f);

    auto& header = table.getHeader();
    const auto add = [&header] (const juce::String& name, Column c, int width, bool visible = true)
    {
        header.addColumn (name, (int) c, width, 28, -1, visible ? juce::TableHeaderComponent::defaultFlags
                                                                : juce::TableHeaderComponent::defaultFlags & ~juce::TableHeaderComponent::visible);
    };
    add ("#", Column::position, 38);
    add ("V", Column::video, 30);
    add (T8 ("✓"), Column::tonight, 30);
    add (T8 ("★"), Column::favorite, 30);
    add ("Titel", Column::title, 240);
    add ("Interpret", Column::artist, 170);
    add ("BPM", Column::bpm, 62);
    add ("Tonart", Column::key, 66);
    add ("Dauer", Column::duration, 56);
    add ("Album", Column::album, 150);
    add ("Genre", Column::genre, 100);
    add ("Tags", Column::tags, 110);
    add ("Kommentar", Column::comment, 160);
    add ("Gespielt", Column::plays, 62);
    add ("Zuletzt", Column::lastPlayed, 110);
    add ("Aufgenommen", Column::added, 110, false);
    header.setSortColumnId (sortColumn, sortForwards);
    if (const auto saved = settings.get ("library.columns", {}).toString(); saved.isNotEmpty())
    {
        header.restoreFromString (saved);
        // Bis 1.4 stand die Spalte weiter rechts und war breiter.
        if (! settings.get ("library.columns.v", false))
        {
            header.moveColumn ((int) Column::video, 0);
            header.setColumnWidth ((int) Column::video, 30);
            header.setColumnVisible ((int) Column::video, true);
        }
    }
    settings.set ("library.columns.v", true);
    // Neue Spalte in einer gespeicherten Anordnung aus älteren Fassungen: die Nummer ganz nach vorne, der Haken neben das V.
    if (! settings.get ("library.columns.played", false))
    {
        header.moveColumn ((int) Column::position, 0);
        header.moveColumn ((int) Column::tonight, 2);
    }
    settings.set ("library.columns.played", true);
    if (const int c = header.getSortColumnId(); c != 0)
    {
        sortColumn = c;
        sortForwards = header.isSortedForwards();
    }

    table.setHeaderHeight (24);
    table.setRowHeight (24);
    table.setMultipleSelectionEnabled (true);
    table.addKeyListener (this);
    table.addMouseListener (this, true);
    sidebar = std::make_unique<Sidebar> (*this);
    for (auto* c : std::initializer_list<juce::Component*> { &search, &importButton, &status, &table, sidebar.get() })
        addAndMakeVisible (c);
    // Bedienung per Controller
    r.markImplemented ("library.scroll");
    scrollPosition = r.get ("library.scroll").get();
    subscriptions.push_back (r.subscribe ("library.scroll", [this] (double v)
    {
        const int step = juce::roundToInt (v - std::exchange (scrollPosition, v));
        if (! rows.empty())
            table.selectRow (juce::jlimit (0, (int) rows.size() - 1, table.getSelectedRow() + step));
    }));
    for (int d = 0; d < AudioEngine::numDecks; ++d)
        subscriptions.push_back (r.subscribe (deckId (d, "load"), [this, d] (double v)
        {
            if (v >= 0.5) loadSelected (d);         // ein laufendes Deck bleibt geschützt
        }));
    library.addChangeListener (this);

    refresh();
}

LibraryPanel::~LibraryPanel()
{
    table.removeKeyListener (this);
    table.removeMouseListener (this);
    library.removeChangeListener (this);
    settings.set ("library.columns", table.getHeader().toString());
}

void LibraryPanel::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // Bei Import und Analyse kommen viele Meldungen pro Sekunde; große Listen jedes Mal zu sortieren würde die Oberfläche bremsen.
    if (! library.isImporting() && library.openAnalyses() == 0)
        refresh();
    else if (! isTimerRunning())
        startTimer (500);
}

void LibraryPanel::refresh()
{
    const auto selected = selection();
    rows = library.query (view, playlist, search.getText(), (Column) table.getHeader().getSortColumnId(), table.getHeader().isSortedForwards());
    positions.clear();
    if (isOrdered())
        for (auto id : library.query (view, playlist, {}, (Column) 0, true))
            positions.try_emplace (id, (int) positions.size() + 1);
    playTimes.clear();
    if (view == View::history) playTimes = library.getPlayTimes (playlist);
    updating = true;
    table.updateContent();
    juce::SparseSet<int> set;
    for (int i = 0; i < (int) rows.size() && ! selected.empty(); ++i)
        if (std::find (selected.begin(), selected.end(), rows[(size_t) i]) != selected.end())
            set.addRange ({ i, i + 1 });
    table.setSelectedRows (set, juce::dontSendNotification);
    updating = false;
    table.repaint();
    sidebar->rebuild();
    placeEditor();

    auto text = juce::String (rows.size()) + (rows.size() == 1 ? " Track" : " Tracks");
    if (library.isImporting())
    {
        const auto [done, total] = library.getImportProgress();
        text << (library.isExporting() ? T8 (" · Export") : T8 (" · Einlesen")) << (total > 0 ? " " + juce::String (done) + " / " + juce::String (total) : juce::String (" ..."));
    }
    else if (library.isChecking())                text << T8 (" · Ordner werden geprüft");
    if (const int n = library.openAnalyses())     text << T8 (" · Analyse: noch ") << n;
    status.setText (text, juce::dontSendNotification);
    repaint();
}

void LibraryPanel::show (View v, std::int64_t id)
{
    // Ein weiterer Klick auf dieselbe Liste stellt ihre eigene Reihenfolge wieder her.
    if (v == view && id == playlist && ! ((v == View::history || v == View::playlist) && table.getHeader().getSortColumnId() != 0))
        return;
    view = v;
    playlist = id;
    // Historie und Playlists erscheinen in ihrer eigenen Reihenfolge, bis eine Spalte angeklickt wird.
    const bool ordered = v == View::history || v == View::playlist;
    updating = true;
    table.getHeader().setSortColumnId (ordered ? 0 : sortColumn, sortForwards);
    updating = false;
    table.deselectAllRows();
    exportButton.setVisible (ordered);
    resized();
    refresh();
}

juce::String LibraryPanel::listName() const
{
    for (auto& s : library.getSessions())
        if (view == View::history && s.id == playlist) return s.name();
    for (auto& p : library.getPlaylists())
        if (view == View::playlist && p.id == playlist) return p.name;
    return {};
}

void LibraryPanel::exportText (View v, std::int64_t id, const juce::String& name)
{
    auto file = name;
    if (v == View::history)
        for (auto& s : library.getSessions())
            if (s.id == id) file = "Gespielt " + juce::Time (s.startedAt).formatted ("%Y-%m-%d %H-%M");
    const auto text = library.toText (library.query (v, id, {}, (Column) 0, true));
    chooser = std::make_unique<juce::FileChooser> ("Liste als Text speichern", juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                                       .getChildFile (juce::File::createLegalFileName (file) + ".txt"), "*.txt");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting, [this, text] (const juce::FileChooser& c)
    {
        const auto target = c.getResult();
        if (target == juce::File()) return;
        // Mit Kennung am Anfang, damit jedes Programm die Umlaute richtig liest.
        const bool ok = target.replaceWithText (juce::String::charToString ((juce::juce_wchar) 0xfeff) + text, false, false, nullptr);
        if (library.onMessage) library.onMessage ((ok ? juce::String ("Gespeichert: ") : T8 ("Speichern nicht möglich: ")) + target.getFullPathName());
    });
}

bool LibraryPanel::isInterestedInDragSource (const SourceDetails& d)
{
    // Umsortieren nur in der eigenen Reihenfolge der vollständigen Playlist.
    const int sorted = table.getHeader().getSortColumnId();
    return view == View::playlist && (sorted == 0 || (sorted == (int) Column::position && table.getHeader().isSortedForwards())) && search.isEmpty() && d.description.toString().startsWith ("tracks:")
           && d.sourceComponent != nullptr && table.isParentOf (d.sourceComponent.get());
}

void LibraryPanel::itemDragMove (const SourceDetails& d)
{
    const auto p = table.getLocalPoint (this, d.localPosition);
    setInsertRow (table.getLocalBounds().contains (p) ? table.getInsertionIndexForPosition (p.x, p.y) : -1);
}

void LibraryPanel::itemDropped (const SourceDetails& d)
{
    itemDragMove (d);
    if (const int row = insertRow; row >= 0)
        library.moveInPlaylist (playlist, idsFrom (d.description), row);
    setInsertRow (-1);
}

void LibraryPanel::sortOrderChanged (int column, bool forwards)
{
    if (updating)
        return;
    if (column != 0 && view != View::history && view != View::playlist)
    {
        sortColumn = column;
        sortForwards = forwards;
    }
    refresh();
}

LibraryPanel::Ids LibraryPanel::selection() const
{
    Ids ids;
    const auto set = table.getSelectedRows();
    for (int i = 0; i < set.size(); ++i)
        if (set[i] < (int) rows.size())
            ids.push_back (rows[(size_t) set[i]]);
    return ids;
}

void LibraryPanel::selectedRowsChanged (int)
{
    if (updating)
        return;
    const auto ids = selection();
    const auto id = ids.empty() ? 0 : ids.front();
    if (id == coverId)
        return;
    coverId = id;
    cover = {};
    repaint (coverArea);
    if (auto* t = library.find (id); t != nullptr && ! coverArea.isEmpty())
        library.loadCover (t->file(), [safe = SafePointer<LibraryPanel> (this), id] (juce::Image image)
        {
            if (safe != nullptr && safe->coverId == id) { safe->cover = image; safe->repaint (safe->coverArea); }
        });
}

//==============================================================================
void LibraryPanel::resized()
{
    auto area = getLocalBounds().reduced (6);
    auto top = area.removeFromTop (24);
    top.removeFromLeft (84);
    search.setBounds (top.removeFromRight (juce::jmin (260, top.getWidth() / 2)));
    top.removeFromRight (6);
    importButton.setBounds (top.removeFromLeft (juce::jmin (110, top.getWidth())));
    if (exportButton.isVisible())
    {
        top.removeFromLeft (4);
        exportButton.setBounds (top.removeFromLeft (juce::jmin (84, top.getWidth())));
    }
    status.setBounds (top);
    area.removeFromTop (4);
    auto left = area.removeFromLeft (juce::jlimit (120, 190, area.getWidth() / 6));
    coverArea = left.getHeight() > 300 ? left.removeFromBottom (left.getWidth()).withTrimmedTop (4) : juce::Rectangle<int>();
    sidebar->setBounds (left);
    area.removeFromLeft (4);
    table.setBounds (area);
    placeEditor();
}

void LibraryPanel::paint (juce::Graphics& g)
{
    drawPanel (g, getLocalBounds());
    g.setColour (colours::dimText);
    g.setFont (uiFont (12.0f, true));
    g.drawText ("BIBLIOTHEK", 8, 6, 80, 24, juce::Justification::centredLeft);
    if (! coverArea.isEmpty())
    {
        g.setColour (colours::sunken);
        g.fillRect (coverArea);
        if (cover.isValid())
            g.drawImage (cover, coverArea.toFloat(), juce::RectanglePlacement::centred);
        else
            drawEmptyHint (g, coverArea, coverId != 0 ? "Kein Cover" : "Cover");
    }
}

void LibraryPanel::paintOverChildren (juce::Graphics& g)
{
    if (insertRow >= 0)
    {
        const auto last = table.getRowPosition (juce::jmax (0, juce::jmin (insertRow, (int) rows.size()) - 1), true);
        g.setColour (colours::accent);
        g.fillRect (table.getX(), table.getY() + juce::jlimit (24, table.getHeight() - 2, insertRow == 0 ? last.getY() : last.getBottom()) - 1, table.getWidth(), 3);
    }
    if (! rows.empty())
        return;
    const auto text = search.getText().isNotEmpty() ? T8 ("Keine Treffer")
                    : library.isImporting()         ? T8 ("Import läuft ...")
                    : view == View::all             ? T8 ("Die Bibliothek ist leer. Musikdateien oder Ordner hierher ziehen oder oben auf \"Importieren\" klicken.")
                    : view == View::playlist        ? T8 ("Leere Playlist. Tracks aus \"Alle Tracks\" links auf den Namen ziehen.")
                    : view == View::history         ? T8 ("Dieser Abend ist leer.")
                    : view == View::favorites       ? T8 ("Noch keine Favoriten. In der ersten Spalte anklicken.")
                                                    : T8 ("Keine fehlenden Dateien");
    drawEmptyHint (g, table.getBounds().withTrimmedTop (24), text);
}

void LibraryPanel::paintRowBackground (juce::Graphics& g, int row, int w, int h, bool selected)
{
    if (row == dropRow || selected || row % 2 == 1)
    {
        g.setColour (row == dropRow ? colours::warning.withAlpha (0.35f) : selected ? colours::accent.withAlpha (0.28f) : colours::panel.withAlpha (0.7f));
        g.fillRect (0, 0, w, h);
    }
}

juce::String LibraryPanel::cellText (const LibraryTrack& t, Column c) const
{
    const auto date = [] (std::int64_t ms) { return ms > 0 ? juce::Time (ms).formatted ("%d.%m.%y %H:%M") : juce::String(); };
    switch (c)
    {
        case Column::favorite:   break;
        case Column::position:
            if (const auto it = positions.find (t.stored.id); it != positions.end()) return juce::String (it->second);
            break;
        case Column::tonight:
            if (const auto at = library.playedTonight (t.stored.id); at > 0) return "Heute schon gespielt, " + juce::Time (at).formatted ("%H:%M") + " Uhr";
            break;
        case Column::title:      return t.stored.title;
        case Column::artist:     return t.stored.artist;
        case Column::album:      return t.album;
        case Column::genre:      return t.genre;
        case Column::bpm:        return t.stored.bpm > 0.0 ? juce::String (t.stored.bpm, 2) : (t.analyzed ? "-" : "...");
        case Column::key:        return t.stored.key >= 0 ? keyText (t.stored.key) : (t.analyzed ? "-" : "...");
        case Column::duration:   return juce::String ((int) t.duration / 60) + ":" + juce::String ((int) t.duration % 60).paddedLeft ('0', 2);
        case Column::tags:       return t.tags;
        case Column::comment:    return t.comment;
        case Column::plays:      return t.playCount > 0 ? juce::String (t.playCount) : juce::String();
        case Column::added:      return date (t.addedAt);
        case Column::video:
        {
            const auto v = library.countVideos (t.stored.id);
            return v.automatic ? T8 ("Video über den Dateinamen gefunden") : v.count == 1 ? T8 ("Video fest zugeordnet") : v.count > 1 ? juce::String (v.count) + " Videos fest zugeordnet"
                 : library.getVideos (t.stored.id).has_value() ? juce::String ("Bewusst ohne Video") : juce::String();
        }
        case Column::lastPlayed:
            if (const auto it = playTimes.find (t.stored.id); it != playTimes.end()) return juce::Time (it->second).formatted ("%H:%M");
            return date (t.lastPlayed);
    }
    return {};
}

void LibraryPanel::paintCell (juce::Graphics& g, int row, int column, int w, int h, bool)
{
    auto* t = row < (int) rows.size() ? library.find (rows[(size_t) row]) : nullptr;
    if (t == nullptr)
        return;
    if (column == (int) Column::favorite)
    {
        juce::Path star;
        star.addStar ({ (float) w * 0.5f, (float) h * 0.5f }, 5, 3.0f, 6.5f);
        g.setColour (t->favorite ? colours::warning : colours::outline);
        g.fillPath (star);
        return;
    }
    const bool played = library.playedTonight (t->stored.id) > 0;
    if (column == (int) Column::tonight)
    {
        if (played)
        {
            juce::Path check;
            const juce::Point<float> c ((float) w * 0.5f, (float) h * 0.5f);
            check.startNewSubPath (c.translated (-5.5f, 0.0f));
            check.lineTo (c.translated (-1.5f, 4.0f));
            check.lineTo (c.translated (5.5f, -4.5f));
            g.setColour (colours::accent);
            g.strokePath (check, juce::PathStrokeType (2.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
        return;
    }
    if (column == (int) Column::position)
    {
        // In Playlist und Historie die feste Stelle, sonst einfach die Zeile
        g.setColour (colours::dimText);
        g.setFont (uiFont (12.0f));
        g.drawText (isOrdered() ? cellText (*t, Column::position) : juce::String (row + 1), 0, 0, w - 6, h, juce::Justification::centredRight, false);
        return;
    }
    if (column == (int) Column::video)
    {
        // Hell = fest zugeordnet, blass = selbst gefunden
        if (const auto v = library.countVideos (t->stored.id); v.count > 0)
        {
            g.setColour (v.automatic ? colours::dimText : colours::accent);
            g.setFont (uiFont (14.0f, true));
            g.drawText ("V", 0, 0, w, h, juce::Justification::centred, false);
        }
        return;
    }
    // Heute schon gespielte Tracks treten zurück, in der Historie selbst nicht.
    const float strength = (column == (int) Column::title ? 1.0f : 0.75f) * (played && view != View::history ? 0.55f : 1.0f);
    g.setColour (t->missing ? juce::Colour (0xffe06666) : colours::text.withAlpha (strength));
    g.setFont (uiFont (14.0f));
    const bool number = column == (int) Column::bpm || column == (int) Column::duration || column == (int) Column::plays;
    const bool lens = row == hoverRow && column == hoverColumn && lensText (row, column).isNotEmpty();
    g.drawText ((t->missing && column == (int) Column::title ? "[fehlt] " : "") + cellText (*t, (Column) column), 5, 0, w - (lens ? lensWidth + 5 : 10), h,
                number ? juce::Justification::centredRight : juce::Justification::centredLeft, true);
    if (lens)
    {
        const juce::Point<float> centre ((float) w - lensWidth * 0.5f - 1.0f, (float) h * 0.5f - 1.0f);
        g.setColour (hoverLens ? colours::accent : colours::dimText);
        g.drawEllipse (juce::Rectangle<float> (9.0f, 9.0f).withCentre (centre), 1.6f);
        g.drawLine ({ centre.translated (3.4f, 3.4f), centre.translated (7.0f, 7.0f) }, 2.0f);
    }
}

juce::String LibraryPanel::lensText (int row, int column) const
{
    auto* t = row >= 0 && row < (int) rows.size() ? library.find (rows[(size_t) row]) : nullptr;
    if (t == nullptr || (column != (int) Column::title && column != (int) Column::artist))
        return {};
    auto text = cellText (*t, (Column) column).removeCharacters ("\"").trim();
    // Beim Titel zählt der Teil vor der Klammer, damit auch Remixe und andere Fassungen erscheinen.
    if (column == (int) Column::title)
        if (const auto name = text.initialSectionNotContaining ("([").trim(); name.isNotEmpty())
            text = name;
    return text;
}

bool LibraryPanel::isOnLens (int row, int column, const juce::MouseEvent& e) const
{
    auto& header = table.getHeader();
    const auto cell = header.getColumnPosition (header.getIndexOfColumnId (column, true));
    const int x = e.getEventRelativeTo (&header).x;
    return x >= cell.getRight() - lensWidth && x < cell.getRight() && lensText (row, column).isNotEmpty();
}

void LibraryPanel::setHover (int row, int column, bool onLens)
{
    if (row == hoverRow && column == hoverColumn && onLens == hoverLens)
        return;
    const int before = std::exchange (hoverRow, row);
    hoverColumn = column;
    hoverLens = onLens;
    for (int r : { before, row })
        if (r >= 0) table.repaintRow (r);
}

void LibraryPanel::mouseMove (const juce::MouseEvent& e)
{
    const auto p = e.getEventRelativeTo (&table).getPosition();
    const int row = table.getRowContainingPosition (p.x, p.y);
    const int column = row < 0 ? 0 : table.getHeader().getColumnIdAtX (e.getEventRelativeTo (&table.getHeader()).x);
    setHover (row, column, row >= 0 && isOnLens (row, column, e));
}

juce::String LibraryPanel::getCellTooltip (int row, int column)
{
    auto* t = row < (int) rows.size() ? library.find (rows[(size_t) row]) : nullptr;
    if (t != nullptr && hoverLens && row == hoverRow && column == hoverColumn)
        return T8 ("Alle Tracks durchsuchen: ") + lensText (row, column);
    return t == nullptr ? juce::String() : column == (int) Column::title ? t->path : cellText (*t, (Column) column);
}

//==============================================================================
void LibraryPanel::load (int deck, std::int64_t id)
{
    auto* t = library.find (id);
    if (t == nullptr)
        return;
    if (! t->file().existsAsFile())
    {
        if (library.onMessage)
            library.onMessage (T8 ("Datei nicht gefunden: ") + t->path + T8 (" (Rechtsklick, dann \"Datei suchen\")"));
        return;
    }
    if (deck >= 2)
        registry.get ("ui.fourdecks").set (1.0);
    audio.loader.load (deck, t->file());
}

void LibraryPanel::loadSelected (int deck)
{
    const int row = table.getSelectedRow();
    juce::String problem;
    if (row < 0 || row >= (int) rows.size()) problem = T8 ("Erst einen Song in der Bibliothek wählen.");
    else if (! juce::exactlyEqual (audio.engine.deck (deck).getPosition().framesPerSecond, 0.0)) problem = "Deck " + deckLetter (deck) + T8 (" läuft - zum Laden erst anhalten.");
    else return load (deck, rows[(size_t) row]);
    if (library.onMessage) library.onMessage (problem);
}

void LibraryPanel::loadToFreeDeck (int row)
{
    if (row < 0 || row >= (int) rows.size())
        return;
    // Leeres Deck zuerst, dann das erste stehende.
    int target = -1;
    for (int d = registry.get ("ui.fourdecks").isOn() ? AudioEngine::numDecks : 2; --d >= 0;)
        if (audio.engine.deck (d).getPosition().framesPerSecond == 0.0 && ! audio.loader.isLoading (d))
            if (target < 0 || audio.loader.getTrack (d) == nullptr || audio.loader.getTrack (target) != nullptr)
                target = d;
    if (target >= 0)
        load (target, rows[(size_t) row]);
    else if (library.onMessage)
        library.onMessage ("Kein freies Deck - zum Laden erst eines anhalten.");
}

void LibraryPanel::cellDoubleClicked (int row, int column, const juce::MouseEvent& e)
{
    // Lädt bewusst nichts auf ein Deck. Der erste Klick auf die Lupe sucht schon.
    if (tagField (column) >= 0 && row >= 0 && row < (int) rows.size() && ! isOnLens (row, column, e))
        editCell (rows[(size_t) row], column);
}

void LibraryPanel::cellClicked (int row, int column, const juce::MouseEvent& e)
{
    if (row >= (int) rows.size())
        return;
    if (e.mods.isPopupMenu())
        showTrackMenu (column);
    else if (isOnLens (row, column, e))
    {
        search.setText (lensText (row, column), juce::dontSendNotification);
        if (view == View::all) refresh();
        else show (View::all);
    }
    else if (column == (int) Column::favorite)
        if (auto* t = library.find (rows[(size_t) row]))
            library.setFavorite (t->stored.id, ! t->favorite);
}

void LibraryPanel::deleteKeyPressed (int)
{
    const auto ids = selection();
    if (ids.empty())
        return;
    if (view == View::playlist)      library.removeFromPlaylist (playlist, ids);
    else if (view == View::history)  library.removeFromSession (playlist, ids);
    else                        confirmRemove (ids);
}

juce::var LibraryPanel::getDragSourceDescription (const juce::SparseSet<int>& set)
{
    juce::StringArray ids;
    for (int i = 0; i < set.size(); ++i)
        if (set[i] < (int) rows.size())
            ids.add (juce::String (rows[(size_t) set[i]]));
    return "tracks:" + ids.joinIntoString (",");
}

void LibraryPanel::fileDragMove (const juce::StringArray& paths, int x, int y)
{
    const bool videos = std::all_of (paths.begin(), paths.end(), [] (auto& p) { return isVideoFile (juce::File (p)); });
    const auto p = table.getLocalPoint (this, juce::Point<int> (x, y));
    const int row = videos && table.getLocalBounds().contains (p) ? table.getRowContainingPosition (p.x, p.y) : -1;
    setDropRow (row < (int) rows.size() ? row : -1);
}

void LibraryPanel::filesDropped (const juce::StringArray& paths, int x, int y)
{
    juce::Array<juce::File> files;
    for (auto& p : paths) files.add (juce::File (p));
    fileDragMove (paths, x, y);
    const int row = std::exchange (dropRow, -1);
    table.repaint();
    if (files.size() == 1 && files[0].hasFileExtension ("m3u8"))
        return importPlaylist (files[0]);
    if (files.size() == 1 && files[0].isDirectory() && ! MusicLibrary::findPlaylistFiles (files[0]).isEmpty())
        return importPlaylistFolder (files[0]);
    auto* target = row >= 0 ? library.find (rows[(size_t) row]) : nullptr;
    if (target == nullptr)
        return library.import (files);

    const auto id = target->stored.id;
    // mp4 kann Song oder Video sein, alles andere ist eindeutig.
    if (std::none_of (files.begin(), files.end(), [] (auto& f) { return AudioDecoder::isSupported (f); }))
        return audio.video.addSongVideos (id, files);
    juce::PopupMenu m;
    m.addItem ("Als Video zu \"" + target->stored.title + "\"", [this, id, files] { audio.video.addSongVideos (id, files); });
    m.addItem ("Als Track in die Bibliothek", [this, files] { library.import (files); });
    m.showMenuAsync ({});
}

void LibraryPanel::showTrackMenu (int column)
{
    const auto ids = selection();
    auto* first = ids.empty() ? nullptr : library.find (ids.front());
    if (first == nullptr)
        return;
    const auto id = ids.front();
    juce::PopupMenu m, lists;
    if (tagField (column) >= 0 && ids.size() == 1 && first->file().existsAsFile())
    {
        m.addItem (table.getHeader().getColumnName (column) + T8 (" ändern"), [this, id, column] { editCell (id, column); });
        m.addSeparator();
    }
    for (int d = 0; d < AudioEngine::numDecks; ++d)
        m.addItem ("Auf Deck " + deckLetter (d) + " laden", ids.size() == 1, false, [this, d, id] { load (d, id); });
    m.addSeparator();
    m.addItem (first->favorite ? "Aus Favoriten entfernen" : "Zu Favoriten", [this, ids, on = ! first->favorite] { for (auto i : ids) library.setFavorite (i, on); });
    for (auto& p : library.getPlaylists())
        lists.addItem (p.name, [this, ids, p] { library.addToPlaylist (p.id, ids); });
    lists.addSeparator();
    lists.addItem ("Neue Playlist ...", [this, ids] { askName ("Neue Playlist", {}, [this, ids] (juce::String n) { library.addToPlaylist (library.createPlaylist (n), ids); }); });
    m.addSubMenu ("Zu Playlist", lists);
    if (view == View::playlist)
        m.addItem ("Aus dieser Playlist entfernen", [this, ids] { library.removeFromPlaylist (playlist, ids); });
    if (view == View::history)
        m.addItem ("Aus der Historie entfernen", [this, ids] { library.removeFromSession (playlist, ids); });
    m.addSeparator();
    m.addItem ("Videos ...", ids.size() == 1, false, [this, id] { showSongVideoEditor (audio, id, this); });
    m.addItem ("Licht ...", ids.size() == 1, false, [this, id] { showSongLightEditor (audio, id, this); });
    m.addItem (T8 ("Alle Angaben ändern ... (F2)"), ids.size() == 1 && first->file().existsAsFile(), false, [this, id] { editTags (id); });
    m.addItem ("Kommentar und Tags ...", ids.size() == 1, false, [this, id] { editNotes (id); });
    m.addItem ("Neu analysieren", [this, ids]
    {
        Ids others;
        for (auto i : ids)
        {
            bool loaded = false;
            for (int d = 0; d < AudioEngine::numDecks && ! loaded; ++d)
                if (const auto t = audio.loader.getTrack (d); t != nullptr && t->libraryId == i)
                {
                    audio.loader.analyzeAgain (d);
                    loaded = true;
                }
            if (! loaded) others.push_back (i);
        }
        library.analyzeAgain (others);
    });
    m.addItem ("Im Explorer zeigen", ids.size() == 1 && first->file().existsAsFile(), false, [file = first->file()] { file.revealToUser(); });
    if (! first->file().existsAsFile())
        m.addItem ("Datei suchen ...", ids.size() == 1, false, [this, id]
        {
            chooser = std::make_unique<juce::FileChooser> (T8 ("Neuen Speicherort wählen"), library.find (id)->file(), AudioDecoder::fileChooserPattern());
            chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this, id] (const juce::FileChooser& c)
            {
                if (c.getResult().existsAsFile()) library.relocate (id, c.getResult());
            });
        });
    m.addSeparator();
    m.addItem ("Aus Bibliothek entfernen ...", [this, ids] { confirmRemove (ids); });
    m.showMenuAsync ({});
}

void LibraryPanel::confirmRemove (Ids ids)
{
    const auto o = juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle ("Aus Bibliothek entfernen")
        .withMessage (juce::String (ids.size()) + T8 (" Track(s) mit Cues, Grid und Notizen aus der Bibliothek entfernen?\nDie Musikdateien selbst bleiben unverändert auf der Festplatte."))
        .withButton ("Entfernen", 1).withButton ("Abbrechen", 0).withAssociatedComponent (this);
    juce::AlertWindow::showAsync (o, [safe = SafePointer<LibraryPanel> (this), ids] (int ok) { if (ok == 1 && safe != nullptr) safe->library.remove (ids); });
}

void LibraryPanel::showImportMenu()
{
    juce::PopupMenu m;
    m.addItem (T8 ("Musikordner hinzufügen (Änderungen werden erkannt) ..."), [this]
    {
        chooseFolder (T8 ("Musikordner wählen"), [this] (juce::File f) { if (const auto r = library.addFolder (f); r.failed() && library.onMessage) library.onMessage (r.getErrorMessage()); });
    });
    m.addItem (T8 ("Musikordner jetzt prüfen"), ! library.getFolders().empty() && ! library.isChecking(), false, [this] { library.checkFolders(); });
    m.addSeparator();
    m.addItem ("Ordner einmalig importieren ...", [this] { chooseFolder ("Ordner mit Musik importieren", [this] (juce::File f) { library.import ({ f }); }); });
    m.addItem ("Dateien ...", [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Musikdateien importieren", juce::File::getSpecialLocation (juce::File::userMusicDirectory), AudioDecoder::fileChooserPattern());
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                              [this] (const juce::FileChooser& c) { if (! c.getResults().isEmpty()) library.import (c.getResults()); });
    });
    m.addItem ("Ordner vom USB-Stick als Playlist importieren ...", [this] { chooseFolder (T8 ("Exportierten Ordner auf dem Stick wählen"), [this] (juce::File f) { importPlaylistFolder (f); }, transferFolder()); });
    m.addItem ("Playlist importieren ...", [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Playlist von Djing importieren", transferFolder(), "*.m3u8");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c) { if (c.getResult().existsAsFile()) importPlaylist (c.getResult()); });
    });
    m.addSeparator();
    m.addItem ("Fehlende Dateien in Ordner suchen ...", ! library.query (View::missing, 0, {}, (Column) 0, true).empty(), false,
               [this] { chooseFolder ("Ordner nach verschobenen Dateien durchsuchen", [this] (juce::File f) { library.searchMissingIn (f); }); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (importButton));
}

//==============================================================================
juce::File LibraryPanel::transferFolder() const
{
    if (const juce::File last (settings.get ("library.transferFolder", {}).toString()); last.isDirectory())
        return last;
    juce::Array<juce::File> roots;
    juce::File::findFileSystemRoots (roots);
    for (auto& r : roots)
        if (r.isOnRemovableDrive() && r.isDirectory())
            return r;
    return juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
}

juce::File LibraryPanel::importFolder() const
{
    if (const juce::File chosen (settings.get ("library.importFolder", {}).toString()); chosen.isDirectory())
        return chosen;
    for (auto& f : library.getFolders())
        if (f.available && juce::File (f.path).isDirectory()) return juce::File (f.path);
    return juce::File::getSpecialLocation (juce::File::userMusicDirectory);
}

juce::File LibraryPanel::importVideoFolder() const
{
    // Nicht in den Musikordner: Dort hielte der Abgleich eine mp4 für einen Song.
    const auto f = audio.video.getVideoFolder();
    return f.isDirectory() ? f : juce::File::getSpecialLocation (juce::File::userMoviesDirectory).getChildFile ("Djing");
}

void LibraryPanel::exportPlaylist (std::int64_t id, const juce::String& name, MusicLibrary::ExportKind kind)
{
    const auto start = [safe = SafePointer<LibraryPanel> (this), id, kind] (juce::File target)
    {
        if (safe == nullptr) return;
        safe->settings.set ("library.transferFolder", (kind == MusicLibrary::ExportKind::list ? target.getParentDirectory() : target).getFullPathName());
        safe->library.exportPlaylist (id, target, kind, safe->audio.video.getFinder(), [safe, kind] (const MusicLibrary::TransferReport& r)
        {
            if (safe == nullptr) return;
            const bool list = kind == MusicLibrary::ExportKind::list;
            safe->showReport (r.error.isEmpty() ? "Playlist exportiert" : "Export abgebrochen", r.name + ": " + juce::String (r.songs) + (r.songs == 1 ? " Song" : " Songs")
                                  + (list ? juce::String() : ", " + juce::String (r.copied) + (r.copied == 1 ? " Datei kopiert" : " Dateien kopiert")) + " · " + r.file.getFullPathName(), r);
        });
    };
    if (kind != MusicLibrary::ExportKind::list)
        return chooseFolder (T8 ("USB-Stick oder Ordner wählen"), start, transferFolder());
    chooser = std::make_unique<juce::FileChooser> ("Playlist exportieren", transferFolder().getChildFile (juce::File::createLegalFileName (name) + ".m3u8"), "*.m3u8");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::warnAboutOverwriting,
                          [start] (const juce::FileChooser& c) { if (c.getResult() != juce::File()) start (c.getResult().withFileExtension ("m3u8")); });
}

void LibraryPanel::importPlaylistFolder (const juce::File& folder)
{
    const auto found = MusicLibrary::findPlaylistFiles (folder);
    if (found.size() == 1) return importPlaylist (found[0]);
    if (found.isEmpty())
    {
        if (library.onMessage) library.onMessage (T8 ("In diesem Ordner liegt keine von Djing exportierte Playlist: ") + folder.getFullPathName());
        return;
    }
    juce::PopupMenu m;
    m.addSectionHeader ("Welche Playlist?");
    for (auto& f : found) m.addItem (f.getFileNameWithoutExtension(), [this, f] { importPlaylist (f); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (importButton));
}

void LibraryPanel::importPlaylist (const juce::File& file)
{
    settings.set ("library.transferFolder", file.getParentDirectory().getFullPathName());
    library.planImport (file, [safe = SafePointer<LibraryPanel> (this)] (std::shared_ptr<MusicLibrary::ImportPlan> plan, juce::String error)
    {
        if (safe == nullptr) return;
        if (plan != nullptr) safe->confirmImport (plan);
        else if (safe->library.onMessage) safe->library.onMessage (error);
    });
}

/** Songs, deren Dateiname hier mehrfach oder mit anderer Länge vorkommt: je Zeile eine Auswahl. */
struct ImportChoices : juce::Component
{
    ImportChoices (const MusicLibrary::ImportPlan& plan, const MusicLibrary& library)
    {
        for (size_t i = 0; i < plan.songs.size(); ++i)
        {
            const auto& song = plan.songs[i];
            if (song.id != 0 || song.choices.empty()) continue;
            const auto& e = plan.list.entries[i];
            auto row = std::make_unique<Row>();
            row->index = i;
            row->name.setText ((e.stored.artist.isNotEmpty() ? e.stored.artist + " - " : juce::String()) + e.stored.title + "  (" + length (e.duration) + ")  " + e.fileName, juce::dontSendNotification);
            row->name.setFont (uiFont (13.0f));
            row->name.setMinimumHorizontalScale (1.0f);
            row->box.addItem (song.file != juce::File() ? "Keiner davon: vom Stick kopieren" : "Keiner davon: weglassen", 1);
            for (size_t n = 0; n < song.choices.size(); ++n)
                if (auto* t = library.find (song.choices[n]))
                    row->box.addItem (length (t->duration) + T8 ("  ·  ") + t->file().getParentDirectory().getFileName() + "\\" + t->file().getFileName() + T8 ("  ·  ")
                                          + (t->stored.artist.isNotEmpty() ? t->stored.artist + " - " : juce::String()) + t->stored.title, (int) n + 2);
            row->box.setSelectedId (1, juce::dontSendNotification);
            list.addAndMakeVisible (row->name);
            list.addAndMakeVisible (row->box);
            rows.push_back (std::move (row));
        }
        view.setViewedComponent (&list, false);
        view.setScrollBarsShown (true, false);
        addAndMakeVisible (view);
        setName ({});
        setSize (560, juce::jmin (6, (int) rows.size()) * 52);
    }
    void resized() override
    {
        view.setBounds (getLocalBounds());
        list.setSize (view.getMaximumVisibleWidth(), (int) rows.size() * 52);
        for (size_t i = 0; i < rows.size(); ++i)
        {
            auto r = juce::Rectangle<int> (0, (int) i * 52, list.getWidth(), 50);
            rows[i]->name.setBounds (r.removeFromTop (22));
            rows[i]->box.setBounds (r.removeFromTop (24));
        }
    }
    void applyTo (MusicLibrary::ImportPlan& plan) const
    {
        for (auto& r : rows)
        {
            auto& song = plan.songs[r->index];
            if (const int n = r->box.getSelectedId() - 2; n >= 0 && n < (int) song.choices.size()) song.id = song.choices[(size_t) n];
            song.choices.clear();
        }
    }
    static juce::String length (double seconds) { const int s = juce::roundToInt (seconds); return juce::String (s / 60) + ":" + juce::String (s % 60).paddedLeft ('0', 2); }

    struct Row { size_t index = 0; juce::Label name; juce::ComboBox box; };
    std::vector<std::unique_ptr<Row>> rows;
    juce::Component list;
    juce::Viewport view;
};

void LibraryPanel::confirmImport (std::shared_ptr<MusicLibrary::ImportPlan> plan)
{
    const auto count = plan->count();
    juce::String text;
    text << count.here << " von " << (int) plan->songs.size() << (plan->songs.size() == 1 ? " Song ist" : " Songs sind") << " schon in der Bibliothek.";
    if (count.toCopy > 0)  text << "\n" << count.toCopy << " neu (" << juce::File::descriptionOfSizeInBytes (count.bytes) << "), Kopie nach:\n" << importFolder().getFullPathName();
    if (plan->videos > 0)  text << "\nVideos: " << plan->videos << ", Kopie nach:\n" << importVideoFolder().getFullPathName();
    if (count.missing > 0) text << "\n" << count.missing << T8 (" fehlen hier und liegen nicht bei der Playlist.");

    if (count.open > 0)    text << "\n" << count.open << (count.open == 1 ? " ist" : " sind") << T8 (" nicht eindeutig. Bitte unten auswählen.");

    auto* w = new juce::AlertWindow ("Playlist \"" + plan->list.name + "\" importieren", text, juce::MessageBoxIconType::NoIcon, this);
    if (plan->existing != 0)
        w->addComboBox ("mode", { "Vorhandene Playlist ersetzen", "Als weitere Playlist anlegen" }, T8 ("Es gibt schon eine mit diesem Namen:"));
    auto choices = std::make_shared<std::unique_ptr<ImportChoices>>();
    if (count.open > 0)
    {
        *choices = std::make_unique<ImportChoices> (*plan, library);
        w->addCustomComponent (choices->get());
    }
    w->addButton ("Importieren", 1, juce::KeyPress (juce::KeyPress::returnKey));
    if (count.toCopy + count.open > 0) w->addButton (T8 ("Ordner ändern ..."), 2);
    w->addButton ("Abbrechen", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, plan, choices, safe = SafePointer<LibraryPanel> (this)] (int choice)
    {
        if (*choices != nullptr) w->removeCustomComponent (0);
        if (safe == nullptr || choice == 0) return;
        if (choice == 2)
            return safe->chooseFolder (T8 ("Musikordner für neue Songs wählen"), [safe, plan] (juce::File f)
            {
                if (safe == nullptr) return;
                safe->settings.set ("library.importFolder", f.getFullPathName());
                safe->confirmImport (plan);
            }, safe->importFolder());
        if (*choices != nullptr) (*choices)->applyTo (*plan);
        auto* mode = w->getComboBoxComponent ("mode");
        safe->library.runImport (plan, safe->importFolder(), safe->importVideoFolder(), mode != nullptr && mode->getSelectedItemIndex() == 0, [safe] (const MusicLibrary::TransferReport& r)
        {
            if (safe == nullptr) return;
            if (r.playlist != 0) safe->show (View::playlist, r.playlist);
            safe->refresh();
            safe->showReport (r.error.isEmpty() ? "Playlist importiert" : "Import abgebrochen", r.name + ": " + juce::String (r.songs) + (r.songs == 1 ? " Song, " : " Songs, ") + juce::String (r.copied) + " neu kopiert", r);
        });
    }), true);
}

void LibraryPanel::showReport (const juce::String& title, const juce::String& text, const MusicLibrary::TransferReport& r)
{
    if (r.error.isEmpty() && r.problems.isEmpty())
    {
        if (library.onMessage) library.onMessage (title + ": " + text);
        return;
    }
    auto lines = r.problems;
    lines.removeString (r.error);
    const int more = lines.size() - 15;
    if (more > 0) { lines.removeRange (15, more); lines.add ("... und " + juce::String (more) + " weitere"); }
    if (r.error.isNotEmpty()) lines.insert (0, r.error);
    for (auto& p : r.problems) juce::Logger::writeToLog (title + ": " + p);
    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::WarningIcon).withTitle (title).withMessage (text + "\n\n" + lines.joinIntoString ("\n"))
                                      .withButton ("OK", 1).withAssociatedComponent (this), nullptr);
}

void LibraryPanel::chooseFolder (const juce::String& title, std::function<void (juce::File)> done, juce::File start)
{
    chooser = std::make_unique<juce::FileChooser> (title, start != juce::File() ? start : juce::File::getSpecialLocation (juce::File::userMusicDirectory));
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories,
                          [done = std::move (done)] (const juce::FileChooser& c) { if (c.getResult().isDirectory()) done (c.getResult()); });
}

void LibraryPanel::askName (const juce::String& title, const juce::String& current, std::function<void (juce::String)> done)
{
    auto* w = new juce::AlertWindow (title, {}, juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("name", current, "Name");
    w->addButton ("OK", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Abbrechen", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, safe = SafePointer<LibraryPanel> (this), done = std::move (done)] (int ok)
    {
        if (const auto name = w->getTextEditorContents ("name").trim(); ok == 1 && safe != nullptr && name.isNotEmpty()) done (name);
    }), true);
}

void LibraryPanel::editCell (std::int64_t id, int column)
{
    finishEdit (true);
    auto* t = library.find (id);
    if (t == nullptr || tagField (column) < 0)
        return;
    if (! t->file().existsAsFile())
    {
        if (library.onMessage) library.onMessage (T8 ("Datei nicht gefunden: ") + t->path);
        return;
    }
    editedId = id;
    editedColumn = column;
    cellEditor = std::make_unique<juce::TextEditor>();
    cellEditor->setFont (uiFont (14.0f));
    cellEditor->setText (cellText (*t, (Column) column), juce::dontSendNotification);
    // Erst nach dem Tastendruck aufräumen: Das Feld darf sich nicht selbst löschen.
    const auto later = [this] (bool save) { return [this, save] { juce::MessageManager::callAsync ([safe = SafePointer<LibraryPanel> (this), save, which = cellEditor.get()] { if (safe != nullptr && which != nullptr && safe->cellEditor.get() == which) { safe->finishEdit (save); safe->table.grabKeyboardFocus(); } }); }; };
    cellEditor->onReturnKey = later (true);
    cellEditor->onEscapeKey = later (false);
    cellEditor->onFocusLost = [this] { juce::MessageManager::callAsync ([safe = SafePointer<LibraryPanel> (this), which = cellEditor.get()] { if (safe != nullptr && which != nullptr && safe->cellEditor.get() == which && ! which->hasKeyboardFocus (true)) safe->finishEdit (true); }); };
    addAndMakeVisible (*cellEditor);
    placeEditor();
    if (cellEditor == nullptr) return;
    cellEditor->grabKeyboardFocus();
    cellEditor->selectAll();
}

void LibraryPanel::placeEditor()
{
    if (cellEditor == nullptr)
        return;
    const auto it = std::find (rows.begin(), rows.end(), editedId);
    const auto cell = it == rows.end() ? juce::Rectangle<int>() : table.getCellPosition (editedColumn, (int) (it - rows.begin()), true)
                                                                       .getIntersection (table.getLocalBounds().withTrimmedTop (table.getHeaderHeight()));
    if (cell.getHeight() < 10 || cell.getWidth() < 10)
        return finishEdit (true);           // Zeile ist nicht mehr zu sehen
    cellEditor->setBounds (cell + table.getPosition());
}

void LibraryPanel::finishEdit (bool save)
{
    if (cellEditor == nullptr)
        return;
    const auto editor = std::move (cellEditor);     // zuerst weg, damit der Fokusverlust nichts doppelt auslöst
    const auto text = editor->getText().trim();
    const auto* t = library.find (editedId);
    if (! save || t == nullptr || text == cellText (*t, (Column) editedColumn))
        return;
    if (text.isEmpty() && editedColumn == (int) Column::title)
    {
        if (library.onMessage) library.onMessage (T8 ("Ein Titel ist nötig, es wurde nichts geändert."));
        return;
    }
    tagfile::Changes changes;
    changes[(size_t) tagField (editedColumn)] = text;
    library.writeTags (editedId, changes);
}

bool LibraryPanel::keyPressed (const juce::KeyPress& k)
{
    const auto ids = selection();
    if (k != juce::KeyPress (juce::KeyPress::F2Key) || ids.size() != 1)
        return false;
    editTags (ids.front());
    return true;
}

void LibraryPanel::editTags (std::int64_t id)
{
    auto* t = library.find (id);
    if (t == nullptr)
        return;
    auto* w = new juce::AlertWindow (T8 ("Angaben zum Song ändern"), T8 ("Wird in die Musikdatei geschrieben: ") + t->file().getFileName() + T8 ("\nTon und Dateiname bleiben unverändert."), juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("title", t->stored.title, "Titel");
    w->addTextEditor ("artist", t->stored.artist, "Interpret");
    w->addTextEditor ("album", t->album, "Album");
    w->addTextEditor ("genre", t->genre, "Genre");
    w->addButton ("In Datei speichern", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Abbrechen", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, id, safe = SafePointer<LibraryPanel> (this), before = tagfile::Values { t->stored.title, t->stored.artist, t->album, t->genre }] (int ok)
    {
        if (ok != 1 || safe == nullptr) return;
        tagfile::Changes changes;
        static const char* const names[] { "title", "artist", "album", "genre" };
        for (size_t i = 0; i < changes.size(); ++i)
            if (const auto text = w->getTextEditorContents (names[i]).trim(); text != before[i]) changes[i] = text;
        if (changes == tagfile::Changes {}) return;
        if (! changes[tagfile::title].has_value() || changes[tagfile::title]->isNotEmpty()) safe->library.writeTags (id, changes);
        else if (safe->library.onMessage) safe->library.onMessage (T8 ("Ein Titel ist nötig, es wurde nichts geändert."));
    }), true);
}

void LibraryPanel::editNotes (std::int64_t id)
{
    auto* t = library.find (id);
    if (t == nullptr)
        return;
    auto* w = new juce::AlertWindow ("Kommentar und Tags", t->stored.title + T8 ("\nWird nur in Djing gespeichert, nicht in der Datei."), juce::MessageBoxIconType::NoIcon, this);
    w->addTextEditor ("comment", t->comment, "Kommentar");
    w->addTextEditor ("tags", t->tags, "Tags (mit Komma getrennt)");
    w->addButton ("Speichern", 1, juce::KeyPress (juce::KeyPress::returnKey));
    w->addButton ("Abbrechen", 0, juce::KeyPress (juce::KeyPress::escapeKey));
    w->enterModalState (true, juce::ModalCallbackFunction::create ([w, id, safe = SafePointer<LibraryPanel> (this)] (int ok)
    {
        if (ok == 1 && safe != nullptr)
            safe->library.setNotes (id, w->getTextEditorContents ("comment").trim(), w->getTextEditorContents ("tags").trim());
    }), true);
}
}
