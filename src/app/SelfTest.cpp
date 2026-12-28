#include "SelfTest.h"
#include "AppContext.h"
#include "audio/AudioDecoder.h"
#include "ui/CurveEditor.h"
#include "ui/LayoutPage.h"
#include "ui/LightWindow.h"
#include "ui/MacroPage.h"
#include "ui/SongLightEditor.h"
#include "ui/MappingEditor.h"
#include "ui/GridEditor.h"
#include "ui/MainComponent.h"
#include "ui/KeyboardPage.h"
#include "ui/SettingsView.h"
#include "ui/VideoDialogs.h"
#include "video/NowPlaying.h"
#include "video/VideoManager.h"
#include <set>
#include <windows.h>
#include <crtdbg.h>

namespace dj
{
static void checkTree (juce::Component& parent, const juce::String& context, juce::StringArray& errors)
{
    juce::Array<juce::Component*> controls;
    for (auto* child : parent.getChildren())
    {
        if (! child->isVisible() || dynamic_cast<juce::TooltipWindow*> (child) != nullptr)
            continue;

        const auto name = juce::String (typeid (*child).name()) + " \"" + child->getName() + "\" " + child->getBounds().toString();
        const bool own = dynamic_cast<BoundButton*> (child) != nullptr || dynamic_cast<BoundSlider*> (child) != nullptr;
        if (own)
        {
            if (child->getWidth() < 14 || child->getHeight() < 14)
                errors.add (context + ": zu klein: " + name);
            if (! parent.getLocalBounds().contains (child->getBounds()))
                errors.add (context + ": ausserhalb: " + name);
            for (auto* other : controls)
                if (other->getBounds().intersects (child->getBounds()))
                    errors.add (context + ": ueberlappt: " + name + " mit \"" + other->getName() + "\" " + other->getBounds().toString());
            if (auto* button = dynamic_cast<BoundButton*> (child))
            {
                const auto font = button->getLookAndFeel().getTextButtonFont (*button, button->getHeight());
                if (juce::GlyphArrangement::getStringWidthInt (font, button->getButtonText()) > button->getWidth() - 2)
                    errors.add (context + ": Text abgeschnitten: " + name);
            }
            controls.add (child);
        }
        else
        {
            checkTree (*child, context, errors);
        }
    }
}

/** Verarbeitet Windows-Nachrichten, ohne die Anwendung mit verschachtelten Schleifen zu bauen. */
static void pumpMessages (int ms)
{
    for (const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms; juce::Time::getMillisecondCounter() < end; juce::Thread::sleep (1))
        for (MSG m; PeekMessageW (&m, nullptr, 0, 0, PM_REMOVE);)
        {
            TranslateMessage (&m);
            DispatchMessageW (&m);
        }
}

/** Synthetischer Beat mit 120 BPM als echte Datei, damit der ganze Weg vom Import bis zum Deck läuft. */
static juce::File writeTestBeat (const juce::File& dir, int number)
{
    const auto file = dir.getChildFile (juce::String ("Selbsttest - Testbeat ") + (juce::StringArray { "Eins", "Zwei", "Drei", "Vier" }[number - 1]) + ".wav");
    juce::Random random (number);
    juce::AudioBuffer<float> x (2, 48000 * 60);
    for (int i = 0; i < x.getNumSamples(); ++i)
    {
        const double beat = std::fmod (i / 24000.0, 1.0), off = std::fmod (beat + 0.5, 1.0);
        const auto v = (float) (0.8 * std::exp (-beat * 9.0) * std::sin (300.0 * std::exp (-beat * 5.0) / 5.0)
                                + 0.25 * std::exp (-off * 25.0) * (random.nextFloat() * 2.0f - 1.0f));
        x.setSample (0, i, v);
        x.setSample (1, i, v);
    }
    file.deleteFile();      // createOutputStream hängt sonst an
    std::unique_ptr<juce::OutputStream> stream = file.createOutputStream();
    if (auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (48000.0).withNumChannels (2).withBitsPerSample (16)))
        writer->writeFromAudioSampleBuffer (x, 0, x.getNumSamples());
    return file;
}

static void runEngine (AppContext& app, int blocks)
{
    float data[4][480];
    float* out[] { data[0], data[1], data[2], data[3] };
    for (int i = 0; i < blocks; ++i)
        app.engine.process (out, 4, 480);
}

/** Echte Engine ohne Gerät: Tracks laden, abspielen und Audioblöcke von Hand rechnen. */
static void loadTestTracks (AppContext& app, const juce::File& dir, juce::StringArray& errors)
{
    auto files = app.startTracks;
    while (files.size() < AudioEngine::numDecks)
        files.add (writeTestBeat (dir, files.size() + 1));

    for (int d = 0; d < AudioEngine::numDecks; ++d)
    {
        std::shared_ptr<Track> track;
        TrackLoader::decode (files[d], std::atomic<bool> { false }, [&] (auto t) { track = t; }, app.library.lookup (files[d]));
        if (track == nullptr)
        {
            errors.add ("Track nicht ladbar: " + files[d].getFullPathName());
            continue;
        }
        if (track->meta.bpm.load() <= 0.0)
            errors.add ("Kein Tempo erkannt: " + track->title);
        for (size_t i = 0; i < 5; ++i)
            track->meta.hotCues[i] = 4.0 + 8.0 * (double) i;
        app.library.save (*track);
        app.loader.assign (d, track);
        app.registry.get (deckId (d, "play")).set (0.0);
    }

    runEngine (app, 1);
    for (int d = 0; d < AudioEngine::numDecks; ++d)
    {
        app.engine.deck (d).seek (48000.0 * (10 + 12 * d));
        app.registry.get (deckId (d, "play")).set (1.0);
    }
    app.registry.get (deckId (0, "loop.active")).set (1.0);
    app.library.createPlaylist ("Warm-up");
    runEngine (app, 100);
}

template <typename T>
static T* findChild (juce::Component& parent, const std::function<bool (T&)>& matches = [] (T&) { return true; })
{
    for (auto* child : parent.getChildren())
    {
        if (auto* t = dynamic_cast<T*> (child); t != nullptr && matches (*t))
            return t;
        if (auto* t = findChild<T> (*child, matches))
            return t;
    }
    return nullptr;
}

static bool savePng (juce::Component&, const juce::File&);

static juce::MouseEvent mouseAt (juce::Component& c, juce::Point<float> p, juce::Point<float> down, int modifiers = juce::ModifierKeys::leftButtonModifier)
{
    const auto now = juce::Time::getCurrentTime();
    return { juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys (modifiers), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &c, &c, now, down, now, 1, p != down };
}

/** Bedient Deck und Bibliothek über dieselben Methoden, die JUCE bei echten Eingaben aufruft. */
static void checkInteraction (AppContext& app, MainComponent& main, juce::StringArray& errors)
{
    const auto expect = [&errors] (bool ok, const char* what) { if (! ok) errors.add (juce::String ("Bedienung: ") + what); };
    auto& r = app.registry;
    auto track = app.loader.getTrack (0);
    auto* wave = findChild<WaveformView> (main);
    auto* cue = findChild<BoundButton> (main, [] (auto& b) { return b.getButtonText() == "2"; });
    auto* range = findChild<BoundButton> (main, [] (auto& b) { return b.getButtonText() == "8%"; });
    auto* table = findChild<juce::TableListBox> (main);
    auto* search = findChild<juce::TextEditor> (main);
    if (track == nullptr || wave == nullptr || cue == nullptr || range == nullptr || table == nullptr || search == nullptr)
        return expect (false, "Bedienelemente nicht gefunden");

    // Titel von Hand festlegen: immer nur ein Deck, erlischt mit dem Stopp
    // Ohne Audiogerät hält AudioDevices die Decks an; der Test drückt Play daher laufend nach.
    std::array<bool, 2> playing { true, true };
    const auto settle = [&] (int ms)
    {
        for (int t = 0; t < ms; t += 20)
        {
            for (int d = 0; d < 2; ++d)
                r.get (deckId (d, "play")).set (playing[(size_t) d] ? 1.0 : 0.0);
            r.dispatchChanges();
            pumpMessages (20);
        }
        r.dispatchChanges();
    };
    auto &titleA = r.get (deckId (0, "title")), &titleB = r.get (deckId (1, "title"));
    settle (400);
    const int automatic = app.nowPlaying.getShownDeck(), chosen = automatic == 0 ? 1 : 0;
    r.get (deckId (chosen, "title")).set (1.0);
    settle (400);
    expect (automatic >= 0 && app.nowPlaying.getShownDeck() == chosen, "TITEL waehlt das Deck nicht");
    r.get (deckId (automatic, "title")).set (1.0);
    settle (400);
    expect (app.nowPlaying.getShownDeck() == automatic && titleA.isOn() != titleB.isOn(), "TITEL gilt nicht fuer genau ein Deck");
    playing[(size_t) automatic] = false;
    settle (2500);
    expect (app.nowPlaying.getShownDeck() == chosen && ! titleA.isOn() && ! titleB.isOn(), "Automatik uebernimmt nach dem Stopp nicht");
    r.get (deckId (automatic, "title")).set (1.0);
    settle (300);
    expect (! r.get (deckId (automatic, "title")).isOn(), "TITEL auf stehendem Deck bleibt an");

    r.get (deckId (0, "loop.active")).set (0.0);
    r.get (deckId (0, "play")).set (0.0);
    r.get (deckId (1, "play")).set (0.0);
    runEngine (app, 30);
    main.updateDisplays();

    const auto before = app.engine.deck (0).getPosition().frame;
    const juce::Point<float> start (200.0f, 20.0f);
    wave->mouseDown (mouseAt (*wave, start, start));
    runEngine (app, 5);
    wave->mouseDrag (mouseAt (*wave, start.translated (-100.0f, 0.0f), start));
    runEngine (app, 60);
    wave->mouseUp (mouseAt (*wave, start.translated (-100.0f, 0.0f), start));
    runEngine (app, 10);
    expect (app.engine.deck (0).getPosition().frame > before + 1000.0, "Ziehen nach links bewegt den Track nicht vorwaerts");

    expect (cue->getToggleState(), "Belegter Hot Cue leuchtet nicht");
    const juce::Point<float> p (5.0f, 5.0f);
    cue->mouseDown (mouseAt (*cue, p, p, juce::ModifierKeys::rightButtonModifier));
    cue->mouseUp (mouseAt (*cue, p, p, juce::ModifierKeys::rightButtonModifier));
    main.updateDisplays();
    expect (track->meta.hotCues[1].load() < 0.0 && ! cue->getToggleState(), "Rechtsklick loescht den Hot Cue nicht");
    expect (track->meta.hotCues[0].load() >= 0.0, "Rechtsklick loescht den falschen Hot Cue");

    range->triggerClick();
    pumpMessages (50);
    r.dispatchChanges();
    expect (range->getButtonText() == "16%", "Pitch-Bereich schaltet nicht um");
    r.get (deckId (0, "range")).set (1.0);

    auto* model = table->getTableListBoxModel();
    const int all = model->getNumRows();
    expect (all >= 2, "Bibliothek zeigt die Tracks nicht");
    search->setText (app.loader.getTrack (1)->title, juce::dontSendNotification);
    search->onTextChange();
    expect (model->getNumRows() == 1, "Suche findet nicht genau einen Track");
    const auto idBefore = track->libraryId;
    const auto deckBefore = app.loader.getTrack (0);
    model->cellDoubleClicked (0, (int) MusicLibrary::Column::bpm, mouseAt (*table, p, p));
    expect (app.loader.getTrack (0) == deckBefore, "Doppelklick laedt einen Song");
    model->returnKeyPressed (0);
    expect (app.loader.getTrack (0) == app.loader.getTrack (1) && app.loader.getTrack (0)->libraryId != idBefore, "Eingabetaste laedt nicht auf das freie Deck");
    model->cellClicked (0, (int) MusicLibrary::Column::favorite, mouseAt (*table, p, p));
    expect (app.library.find (app.loader.getTrack (0)->libraryId)->favorite, "Stern setzt keinen Favoriten");
    search->clear();
    search->onTextChange();
    expect (model->getNumRows() == all, "Leere Suche zeigt nicht alles");

    // Lupe: erscheint unter der Maus, ein Klick sucht, ein Doppelklick lädt nichts
    for (const auto column : { MusicLibrary::Column::title, MusicLibrary::Column::artist })
    {
        auto& header = table->getHeader();
        const auto cell = header.getColumnPosition (header.getIndexOfColumnId ((int) column, true));
        const auto spot = juce::Point<int> (cell.getRight() - 8, table->getRowPosition (0, true).getCentreY()).toFloat();
        const auto wanted = model->getCellTooltip (0, (int) MusicLibrary::Column::artist);
        table->getParentComponent()->mouseMove (mouseAt (*table, spot, spot));
        expect (model->getCellTooltip (0, (int) column).startsWith ("Alle Tracks durchsuchen"), "Lupe erscheint nicht");
        if (column == MusicLibrary::Column::artist) savePng (main, app.settings.getFile().getSiblingFile ("ui-lupe.png"));
        const auto deck = app.loader.getTrack (1);
        model->cellDoubleClicked (0, (int) column, mouseAt (*table, spot, spot));
        expect (app.loader.getTrack (1) == deck, "Doppelklick auf die Lupe laedt einen Song");
        model->cellClicked (0, (int) column, mouseAt (*table, spot, spot));
        expect (search->getText().isNotEmpty() && (column != MusicLibrary::Column::artist || search->getText() == wanted), "Lupe sucht nicht");
        expect (model->getNumRows() == (column == MusicLibrary::Column::title ? 1 : all), "Lupe findet die falschen Songs");
        search->clear();
        search->onTextChange();
    }
    table->getParentComponent()->mouseExit (mouseAt (*table, p, p));

    // Historie und Playlist: links anklicken, umsortieren, wieder zurück
    {
        const auto now = juce::Time::currentTimeMillis();
        std::vector<std::int64_t> played;
        for (int d : { 2, 3 })
            if (const auto t = app.loader.getTrack (d))
            {
                app.library.played (*t, d, now - (4 - d) * 240000);
                played.push_back (t->libraryId);
            }
        const auto list = app.library.createPlaylist ("Gig Samstag");
        app.library.addToPlaylist (list, played);
        app.library.sendSynchronousChangeMessage();
        auto* side = findChild<juce::ListBox> (main, [] (juce::ListBox& l) { return dynamic_cast<juce::ListBoxModel*> (&l) != nullptr; });
        auto* exporter = findChild<juce::TextButton> (main, [] (juce::TextButton& b) { return b.getButtonText().startsWith ("Als TXT"); });
        expect (side != nullptr && exporter != nullptr && ! exporter->isVisible() && app.library.getSessions().size() == 1, "Historie fehlt");
        if (side != nullptr && exporter != nullptr)
        {
            auto* entries = dynamic_cast<juce::ListBoxModel*> (side);
            const auto click = [&] (int row) { entries->listBoxItemClicked (row, mouseAt (*side, p, p)); };
            click (entries->getNumRows() - 1);
            expect (model->getNumRows() == (int) played.size() && exporter->isVisible(), "Historie zeigt nicht die gespielten Tracks");
            expect (model->getCellTooltip (0, (int) MusicLibrary::Column::lastPlayed).length() == 5, "Uhrzeit in der Historie");
            savePng (main, app.settings.getFile().getSiblingFile ("ui-historie.png"));
            click (3);                                      // alphabetisch die erste Playlist
            expect (model->getNumRows() == (int) played.size() && exporter->isVisible(), "Playlist zeigt nicht ihre Tracks");
            auto* panel = dynamic_cast<juce::DragAndDropTarget*> (table->getParentComponent());
            const juce::DragAndDropTarget::SourceDetails inside ("tracks:" + juce::String (played.back()), table->getViewport(), table->getPosition() + juce::Point<int> (60, 26));
            expect (panel != nullptr && panel->isInterestedInDragSource (inside), "Playlist nimmt das Umsortieren nicht an");
            if (panel != nullptr)
            {
                panel->itemDragMove (inside);
                savePng (main, app.settings.getFile().getSiblingFile ("ui-playlist.png"));
                panel->itemDropped (inside);
                expect (app.library.query (MusicLibrary::View::playlist, list, {}, (MusicLibrary::Column) 0, true).front() == played.back(), "Umsortieren wirkt nicht");
            }
            click (0);
            expect (model->getNumRows() == all && ! exporter->isVisible(), "Zurueck zu allen Tracks");
            savePng (main, app.settings.getFile().getSiblingFile ("ui-gespielt.png"));

            // F2: Titel ändern, bis in die Datei und auf das Deck
            int row = 0;
            while (row < all - 1 && ! model->getCellTooltip (row, (int) MusicLibrary::Column::title).endsWith (app.loader.getTrack (3)->file.getFileName())) ++row;
            table->selectRow (row);
            const auto oldTitle = app.loader.getTrack (3)->title;
            const bool opened = table->getParentComponent()->keyPressed (juce::KeyPress (juce::KeyPress::F2Key));
            auto* dialog = dynamic_cast<juce::AlertWindow*> (juce::Component::getCurrentlyModalComponent());
            expect (opened && dialog != nullptr && dialog->getTextEditorContents ("title") == oldTitle, "F2 oeffnet den Dialog nicht");
            if (dialog != nullptr)
            {
                dialog->getTextEditor ("title")->setText (oldTitle + " (Edit)");
                savePng (*dialog, app.settings.getFile().getSiblingFile ("ui-tags.png"));
                dialog->triggerButtonClick ("In Datei speichern");
                for (int i = 0; i < 100 && app.loader.getTrack (3)->title == oldTitle; ++i) pumpMessages (50);
                expect (app.loader.getTrack (3)->title == oldTitle + " (Edit)" && Metadata::read (app.loader.getTrack (3)->file).title == oldTitle + " (Edit)", "Titel kommt nicht in Datei und Deck an");
            }
        }
        // Direkt in der Zelle: Doppelklick, Text, Eingabe; Esc verwirft
        {
            const auto song = app.loader.getTrack (2);
            const auto old = song->artist;
            int row = 0;
            while (row < all - 1 && ! model->getCellTooltip (row, (int) MusicLibrary::Column::title).endsWith (song->file.getFileName())) ++row;
            auto& panel = *table->getParentComponent();
            const auto editor = [&] { return findChild<juce::TextEditor> (panel, [&] (juce::TextEditor& t) { return &t != search && t.getParentComponent() == &panel; }); };
            const auto open = [&] { model->cellDoubleClicked (row, (int) MusicLibrary::Column::artist, mouseAt (*table, p, p)); return editor(); };
            auto* e = open();
            expect (e != nullptr && e->getText() == old, "Zelle laesst sich nicht aendern");
            if (e != nullptr)
            {
                savePng (main, app.settings.getFile().getSiblingFile ("ui-zelle.png"));
                e->setText ("Verworfen");
                e->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
                pumpMessages (100);
                expect (editor() == nullptr && song->artist == old, "Esc verwirft nicht");
                if (e = open(); e != nullptr)
                {
                    e->setText ("Neuer Interpret");
                    e->keyPressed (juce::KeyPress (juce::KeyPress::returnKey));
                    for (int i = 0; i < 100 && song->artist == old; ++i) pumpMessages (50);
                }
                expect (editor() == nullptr && song->artist == "Neuer Interpret" && Metadata::read (song->file).artist == "Neuer Interpret", "Aenderung in der Zelle kommt nicht in der Datei an");
            }
        }
        // Playlist mitnehmen: exportieren, Datei auf die Bibliothek ziehen, Dialog bestätigen
        {
            const auto stick = app.settings.getFile().getSiblingFile ("stick");
            std::optional<MusicLibrary::TransferReport> report;
            app.library.exportPlaylist (list, stick, MusicLibrary::ExportKind::withVideos, app.video.getFinder(), [&] (const auto& x) { report = x; });
            for (int i = 0; i < 200 && ! report.has_value(); ++i) pumpMessages (50);
            expect (report.has_value() && report->error.isEmpty() && report->problems.isEmpty() && report->songs == (int) played.size() && report->file.existsAsFile(), "Playlist exportieren");
            auto* panel = dynamic_cast<juce::FileDragAndDropTarget*> (table->getParentComponent());
            const auto drop = [&] (const juce::File& f)
            {
                panel->filesDropped ({ f.getFullPathName() }, 0, 0);
                juce::AlertWindow* w = nullptr;
                for (int i = 0; i < 100 && w == nullptr; ++i) { pumpMessages (50); w = dynamic_cast<juce::AlertWindow*> (juce::Component::getCurrentlyModalComponent()); }
                expect (w != nullptr, "Importdialog fehlt");
                return w;
            };
            if (report.has_value() && panel != nullptr)
            {
                const auto unknown = report->file.getSiblingFile ("unbekannt.m3u8");
                unknown.replaceWithText (report->file.loadFileAsString().replace ("\"print\":\"", "\"print\":\"x").replace ("\"title\":\"", "\"title\":\"Neu ").replaceFirstOccurrenceOf ("\"file\":\"", "\"file\":\"neu ").replace ("\"duration\":", "\"duration\":9"));
                if (auto* w = drop (unknown))
                {
                    expect (w->getNumButtons() == 3 && w->getComboBoxComponent ("mode") != nullptr, "Dialog fuer neue Songs");
                    expect (findChild<juce::Viewport> (*w) != nullptr, "Auswahl mehrdeutiger Songs fehlt");
                    savePng (*w, app.settings.getFile().getSiblingFile ("ui-import.png"));
                    checkTree (*w, "Importdialog", errors);
                    w->exitModalState (0);
                    pumpMessages (50);
                }
                unknown.deleteFile();
                const auto order = app.library.query (MusicLibrary::View::playlist, list, {}, (MusicLibrary::Column) 0, true);
                const auto lists = app.library.getPlaylists().size();
                app.library.removeFromPlaylist (list, { order.front() });
                if (auto* w = drop (report->file.getParentDirectory()))
                {
                    expect (w->getNumButtons() == 2, "nichts zu kopieren, trotzdem Ordnerwahl");
                    w->exitModalState (1);
                    const auto same = [&] { return app.library.query (MusicLibrary::View::playlist, list, {}, (MusicLibrary::Column) 0, true) == order; };
                    for (int i = 0; i < 100 && ! same(); ++i) pumpMessages (50);
                    expect (same() && app.library.getPlaylists().size() == lists && app.library.size() == all, "Playlist importieren");
                    pumpMessages (100);
                }
            }
        }
        if (auto* lists = dynamic_cast<juce::ListBoxModel*> (side)) lists->listBoxItemClicked (0, mouseAt (*side, p, p));     // der Import zeigt die neue Playlist
        app.settings.getFile().getSiblingFile ("stick").deleteRecursively();
        app.library.deletePlaylist (list);
        app.library.sendSynchronousChangeMessage();
    }

    juce::SparseSet<int> rows;
    for (int i = 0; i < all; ++i)
        if (model->getCellTooltip (i, (int) MusicLibrary::Column::title) == track->file.getFullPathName())
            rows.addRange ({ i, i + 1 });
    auto* deck = findChild<DeckPanel> (main, [] (auto& d) { return d.isVisible(); });
    juce::DragAndDropTarget::SourceDetails drag (model->getDragSourceDescription (rows), table, {});
    expect (deck->isInterestedInDragSource (drag), "Deck nimmt Zeilen nicht an");
    deck->itemDropped (drag);
    const auto end = juce::Time::getMillisecondCounter() + 15000;
    while ((app.loader.isLoading (0) || app.loader.getTrack (0)->file != track->file) && juce::Time::getMillisecondCounter() < end)
        pumpMessages (20);
    expect (app.loader.getTrack (0)->file == track->file, "Ziehen aus der Bibliothek laedt nicht");
    expect (app.loader.getTrack (0)->meta.hotCues[1].load() < 0.0 && app.loader.getTrack (0)->meta.hotCues[4].load() > 0.0, "Cues nach erneutem Laden falsch");
}

static bool savePng (juce::Component& c, const juce::File& file)
{
    const auto image = c.createComponentSnapshot (c.getLocalBounds());
    file.deleteFile();
    juce::FileOutputStream out (file);
    return out.openedOk() && juce::PNGImageFormat().writeImageToStream (image, out);
}

/** Lernmodus über echte Klicks; der Controller selbst ist virtuell. */
static void checkControllers (AppContext& app, MainComponent& main, const juce::File& dir, juce::StringArray& errors)
{
    const auto expect = [&errors] (bool ok, const char* what) { if (! ok) errors.add (juce::String ("Controller: ") + what); };
    auto& r = app.registry;
    const juce::String key ("Testgeraet");
    app.controllers.addVirtualDevice (key, {});
    auto* sync = findChild<BoundButton> (main, [] (auto& b) { return b.getButtonText() == "SYNC" && b.isVisible(); });
    auto* slider = findChild<BoundSlider> (main);
    auto* knob = slider != nullptr ? findChild<juce::Slider> (*slider) : nullptr;
    auto* table = findChild<juce::TableListBox> (main);
    if (sync == nullptr || knob == nullptr || table == nullptr)
        return expect (false, "Bedienelemente nicht gefunden");

    const juce::Point<float> p (4.0f, 4.0f);
    const auto click = [p] (juce::Component& c) { c.mouseDown (mouseAt (c, p, p)); c.mouseUp (mouseAt (c, p, p)); };
    const auto finish = [&] { juce::Thread::sleep (270); app.controllers.tick(); r.dispatchChanges(); };
    r.get ("controller.learn").set (1.0);
    r.dispatchChanges();
    std::vector<double> before;
    for (auto& c : r.all()) before.push_back (c->get());
    click (*sync);
    expect (app.controllers.getLearnTarget().endsWith (".sync"), "Klick waehlt die Taste nicht aus");
    app.controllers.injectMidi (key, juce::MidiMessage::noteOn (1, 50, (juce::uint8) 127));
    finish();
    app.controllers.injectMidi (key, juce::MidiMessage::noteOff (1, 50));
    click (*knob);
    expect (app.controllers.getLearnTarget().isNotEmpty(), "Klick waehlt den Regler nicht aus");
    if (! savePng (main, dir.getChildFile ("lernmodus.png")))
        errors.add ("Screenshot des Lernmodus fehlgeschlagen");
    for (int v = 40; v < 50; ++v)
        app.controllers.injectMidi (key, juce::MidiMessage::controllerEvent (1, 7, v));
    finish();
    for (size_t i = 0; i < before.size(); ++i)
        if (const auto& id = r.all()[i]->spec.id; ! juce::exactlyEqual (before[i], r.all()[i]->get()))
            errors.add ("Controller: Anlernen veraendert " + id);
    expect (app.controllers.getBindings (key).size() == 2, "Anlernen legt nicht zwei Zuordnungen an");
    expect (main.keyPressed (juce::KeyPress (juce::KeyPress::escapeKey)) && ! r.get ("controller.learn").isOn(), "Esc beendet den Lernmodus nicht");
    r.dispatchChanges();
    expect (r.getLearnMode() == nullptr, "Lernmodus bleibt aktiv");

    // Auswahl und Laden vom Controller aus
    table->selectRow (0);
    r.get ("library.scroll").set (r.get ("library.scroll").get() + 1.0);
    r.dispatchChanges();
    expect (table->getSelectedRow() == 1, "library.scroll bewegt die Auswahl nicht");
    const auto wanted = table->getTableListBoxModel()->getCellTooltip (1, (int) MusicLibrary::Column::title);
    const int d = app.loader.getTrack (0)->file.getFullPathName() == wanted ? 1 : 0;      // Deck mit dem anderen Track
    r.get (deckId (d, "play")).set (0.0);
    r.get (deckId (d, "load")).set (1.0);
    r.dispatchChanges();
    const auto end = juce::Time::getMillisecondCounter() + 15000;
    while (app.loader.getTrack (d)->file.getFullPathName() != wanted && juce::Time::getMillisecondCounter() < end)
        pumpMessages (20);
    expect (app.loader.getTrack (d)->file.getFullPathName() == wanted, "deck.load laedt den ausgewaehlten Track nicht");

    // Belegung fuer das Bild des Editors
    const auto profile = ControllerProfile::builtIn()[0];
    app.controllers.setBindings (key, bindingsFromVar (profile.bindings, r, nullptr));
}

/** Farbige Testbilder statt Videos: Die Dekodierung prüft DjingTests, hier geht es um Bedienung und Anzeige. */
/** Bedient den Mapping-Editor mit der Maus und prüft das gerechnete Bild. */
static void checkMapping (AppContext& app, const juce::File& dir, juce::StringArray& errors)
{
    const auto expect = [&errors] (bool ok, const char* what) { if (! ok) errors.add (juce::String ("Mapping: ") + what); };
    const auto shoot = [&] (MappingEditor& e, const char* name)
    {
        pumpMessages (500);
        checkTree (e, "Mapping-Editor", errors);
        expect (savePng (e, dir.getChildFile (name)), "Screenshot");
    };
    auto& video = app.video;
    const auto original = video.getMapping();
    MappingEditor e (app.registry, video);
    auto& c = e.canvas;
    const auto drag = [&c] (MapPoint from, MapPoint to)
    {
        const auto a = c.toScreen (from), b = c.toScreen (to);
        c.mouseDown (mouseAt (c, a, a));
        c.mouseDrag (mouseAt (c, b, a));
        c.mouseUp (mouseAt (c, b, a));
    };
    const auto screen = [&]() -> const MappingScreen& { return video.getMapping().screens[(size_t) e.getOutput()]; };
    const auto near_ = [] (MapPoint a, MapPoint b) { return a.getDistanceFrom (b) < 0.004f; };
    const auto corner = mapping::fittedSlice (16.0f / 9.0f, [&] { const auto s = video.getOutputSize (0); return (float) s.x / (float) s.y; }()).corners[0];
    shoot (e, "mapping-ganzes-bild.png");

    drag (corner, corner + MapPoint (0.12f, 0.17f));
    expect (screen().slices.size() == 1 && near_ (screen().slices[0].corners[0], corner + MapPoint (0.12f, 0.17f)), "Ecke ziehen");
    drag ({ 0.5f, 0.5f }, { 0.56f, 0.47f });
    expect (near_ (screen().slices[0].corners[0], corner + MapPoint (0.18f, 0.14f)), "Fläche verschieben");
    e.undo(); e.undo();
    expect (screen().slices.empty(), "Rückgängig");
    e.redo();
    expect (screen().slices.size() == 1, "Wiederholen");

    e.setTool (MappingEditor::Tool::warp);
    const auto centre = Homography (screen().slices[0].corners).map ({ 1.0f / 3.0f, 1.0f / 3.0f });
    drag (centre, centre + MapPoint (0.08f, 0.09f));
    expect (screen().slices[0].grid.size() == 16 && near_ (Homography (screen().slices[0].corners).map (screen().slices[0].grid[5]), centre + MapPoint (0.08f, 0.09f)), "Kontrollpunkt ziehen");
    shoot (e, "mapping-warping.png");

    e.addSlice();
    expect (screen().slices.size() == 2, "Fläche hinzufügen");
    e.setTool (MappingEditor::Tool::crop);
    drag ({ 1.0f, 1.0f }, { 0.45f, 0.62f });
    expect (near_ (screen().slices[1].crop.getBottomRight(), { 0.45f, 0.62f }) && screen().slices[0].crop.getWidth() > 0.99f, "Ausschnitt ziehen");
    shoot (e, "mapping-ausschnitt.png");

    e.setTool (MappingEditor::Tool::corners);
    e.addMask();
    drag ({ 0.3f, 0.3f }, { 0.12f, 0.22f });
    expect (screen().masks.size() == 1 && near_ (screen().masks[0].points[0], { 0.12f, 0.22f }), "Maskenpunkt ziehen");
    const auto edge = c.toScreen ({ 0.7f, 0.42f });
    c.mouseDoubleClick (mouseAt (c, edge, edge));
    expect (screen().masks[0].points.size() == 5, "Maskenpunkt setzen");
    shoot (e, "mapping-maske.png");

    video.savePreset ("Probe");
    const auto saved = video.getMapping();
    expect (! video.isPresetModified(), "Preset gespeichert");
    e.keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
    expect (screen().masks[0].points.size() == 4, "Maskenpunkt entfernen");
    e.keyPressed (juce::KeyPress (juce::KeyPress::deleteKey));
    expect (screen().masks.empty() && video.isPresetModified(), "Maske entfernen");
    video.loadPreset ("Probe");
    expect (video.getMapping() == saved, "Preset laden");
    app.registry.get ("video.testpattern").set (2.0);
    shoot (e, "mapping-testbild.png");
    app.registry.get ("video.testpattern").set (0.0);
    video.deletePreset ("Probe");
    video.setMapping (original);
}

static void checkVideo (AppContext& app, MainComponent& main, const juce::File& dir, juce::StringArray& errors)
{
    const auto expect = [&errors] (bool ok, const char* what) { if (! ok) errors.add (juce::String ("Video: ") + what); };
    auto& r = app.registry;
    const auto pictures = dir.getChildFile ("bilder");
    pictures.createDirectory();
    juce::Array<juce::File> files;
    for (int i = 0; i < 6; ++i)
    {
        juce::Image image (juce::SoftwareImageType().create (juce::Image::RGB, 640, 360, false));
        juce::Graphics g (image);
        g.setGradientFill ({ juce::Colour::fromHSV ((float) i / 6.0f, 0.9f, 0.9f, 1.0f), 0.0f, 0.0f, juce::Colour::fromHSV ((float) i / 6.0f + 0.15f, 0.9f, 0.25f, 1.0f), 640.0f, 360.0f, false });
        g.fillAll();
        g.setColour (juce::Colours::white);
        g.setFont (juce::Font (juce::FontOptions (150.0f)));
        g.drawText (juce::String (i + 1), image.getBounds(), juce::Justification::centred);
        files.add (pictures.getChildFile ("Clip " + juce::String (i + 1) + ".png"));
        files.getLast().deleteFile();
        juce::FileOutputStream out (files.getLast());
        juce::PNGImageFormat().writeImageToStream (image, out);
    }
    for (auto* id : { "ui.fourdecks", "ui.show.library", "ui.show.video", "ui.show.mixer" }) r.get (id).set (1.0);
    r.get ("ui.show.effects").set (0.0);
    r.dispatchChanges();
    main.setSize (1920, 1080);
    auto* panel = findChild<VideoPanel> (main);
    if (panel == nullptr) return expect (false, "Panel fehlt");
    panel->alwaysActive = true;
    pumpMessages (300);

    const auto at = [&] (VideoPanel::Cell c) { return panel->cellBounds (c).getCentre(); };
    const auto drop = [&] (VideoPanel::Cell c, juce::Array<juce::File> list)
    {
        juce::StringArray paths;
        for (auto& f : list) paths.add (f.getFullPathName());
        panel->filesDropped (paths, at (c).x, at (c).y);
    };
    drop ({ 1, 0 }, { files[0], files[1], files[2] });
    drop ({ 2, 1 }, { files[3] });
    drop ({ 0, numDecks }, { files[4] });
    drop ({ 0, 0 }, { files[5] });
    expect (app.video.getClip (0, 2).file == files[2] && app.video.getClip (1, 1).file == files[3], "Ablegen auf Zellen");
    expect (app.video.getFallback() == files[4] && app.video.getDeckState (0).videos.size() == 1, "Ablegen auf Songzeile");
    juce::DragAndDropTarget::SourceDetails drag ("clip:0:2", panel, at ({ 3, 5 }));
    expect (panel->isInterestedInDragSource (drag), "Zelle nimmt Clip nicht an");
    panel->itemDropped (drag);
    expect (app.video.getClip (2, 5).file == files[2] && app.video.getClip (0, 2).isEmpty(), "Clip verschieben");

    r.get ("video.layer.2.scale").set (-0.5);
    r.get ("video.layer.2.x").set (0.5);
    for (const auto c : { VideoPanel::Cell { 1, 1 }, { 2, 1 } })
    {
        const auto p = at (c).toFloat();
        panel->mouseDown (mouseAt (*panel, p, p));
        panel->mouseUp (mouseAt (*panel, p, p));
    }
    bool started = false;
    for (int i = 0; i < 150 && ! started; ++i)
    {
        pumpMessages (20);
        const auto s = app.video.getEngine().getStatus();
        started = s.active[0] == 1 && s.active[1] == 1 && s.live.isValid();
    }
    expect (started, "Klick startet die Clips nicht");
    for (auto& f : files) app.video.getThumbnail (f);
    pumpMessages (800);
    panel->update();
    if (! savePng (main, dir.getChildFile ("video.png"))) expect (false, "Screenshot");
    r.get ("video.layer.2.scale").set (0.0);
    r.get ("video.layer.2.x").set (0.0);

    for (int level = 0; level < 2; ++level)
    {
        LayerInspector inspector (r, level);
        checkTree (inspector, "Layer-Einstellungen", errors);
        savePng (inspector, dir.getChildFile (level == 0 ? "video-song.png" : "video-layer.png"));
    }
    ClipEditor clip (app.video, 0, 1);
    savePng (clip, dir.getChildFile ("video-clip.png"));
    checkMapping (app, dir, errors);
    const auto id = app.loader.getTrack (0)->libraryId;
    app.library.setVideos (id, std::vector<SongVideo> { SongVideo { files[0], 12.5 }, SongVideo { files[1] } });
    SongVideoEditor editor (app.audio, id);
    pumpMessages (1500);
    checkTree (editor, "Videos zum Song", errors);
    savePng (editor, dir.getChildFile ("video-zuordnung.png"));
}

/** Belegt Tasten über die Einstellungsseite um und drückt sie im Hauptfenster. */
static void checkKeyboard (AppContext& app, MainComponent& main, const juce::File& dir, juce::StringArray& errors)
{
    const auto expect = [&errors] (bool ok, const char* what) { if (! ok) errors.add (juce::String ("Tastatur: ") + what); };
    auto& r = app.registry;
    KeyMap keys (app.settings);
    SettingsView view (r, app.audio, app.settings);
    view.showTab (1);
    auto* page = findChild<KeyboardPage> (view);
    if (page == nullptr) return expect (false, "Seite fehlt");
    const juce::KeyPress space (juce::KeyPress::spaceKey), ctrlK ('k', juce::ModifierKeys::ctrlModifier, 0);
    const auto counts = [&r] (const char* id, const auto& press) { auto& c = r.get (id); const auto n = c.pressCount(); const bool used = press(); c.set (0.0); return used && c.pressCount() == n + 1; };

    for (size_t i = 0; i < KeyMap::actions().size(); ++i)
    {
        const auto& a = KeyMap::actions()[i];
        expect (r.get (a.id).isImplemented(), "Funktion ohne Wirkung");
        expect (! a.standard.isValid() || (keys.find (a.standard) == a.id && KeyMap::whyReserved (a.standard).isEmpty()), "Standardtaste doppelt oder gesperrt");
    }
    page->capture ("deck.1.sync");
    expect (page->keyPressed (space) && keys.find (space) == "deck.1.sync", "Leertaste belegen");
    page->capture ("deck.2.hotcue.1");
    page->keyPressed (juce::KeyPress (juce::KeyPress::escapeKey));
    expect (! page->keyPressed (space) && ! keys.get ("deck.2.hotcue.1").isValid(), "Esc bricht nicht ab");
    page->capture ("deck.2.hotcue.1");
    page->keyPressed (juce::KeyPress ('f', juce::ModifierKeys::ctrlModifier, 0));
    expect (! keys.get ("deck.2.hotcue.1").isValid(), "feste Taste vergeben");
    page->keyPressed (juce::KeyPress ('d'));                // gehoert noch "Takt vor" auf Deck B
    expect (keys.find (juce::KeyPress ('d')) == "deck.2.hotcue.1" && ! keys.get ("deck.2.bar.forward").isValid(), "Taste wird nicht umgehaengt");
    page->capture ("deck.2.bar.forward");
    page->keyPressed (ctrlK);
    expect (counts ("deck.2.bar.forward", [&] { return main.keyPressed (ctrlK); }), "neue Taste wirkt nicht im Hauptfenster");
    if (! savePng (view, dir.getChildFile ("einstellungen-tastatur.png"))) expect (false, "Screenshot");
    checkTree (view, "Tastatur-Seite", errors);

    app.settings.save();
    SettingsManager reloaded (app.settings.getFile());
    expect (KeyMap (reloaded).find (ctrlK) == "deck.2.bar.forward" && KeyMap (reloaded).find (juce::KeyPress ('d')) == "deck.2.hotcue.1", "Belegung wird nicht gespeichert");
    keys.resetAll();
    app.settings.save();
    SettingsManager again (app.settings.getFile());
    expect (KeyMap (again).find (juce::KeyPress ('d')) == "deck.2.bar.forward" && KeyMap (again).find (space).isEmpty(), "Standard wiederherstellen");
}

/** Patch, Bedienung und Ansichten des Lichtfensters. Die Ausgabe bleibt aus, es geht nichts ins Netz. */
static void checkLight (AppContext& app, const juce::File& dir, juce::StringArray& errors)
{
    const auto expect = [&errors] (bool ok, const char* what) { if (! ok) errors.add (juce::String ("Licht: ") + what); };
    auto& r = app.registry;
    auto& light = app.light;
    expect (! r.get ("light.output").isOn() && ! r.get ("light.strobe").isOn(), "Ausgabe oder Stroboskop beim Start an");
    expect (light.add ("builtin:dsrgbw", T8 ("6 Kanäle"), "PAR", 8, 0, 0).wasOk(), "Lampen anlegen");
    juce::String key;
    expect (light.saveCustom (key, "Beispiel", "Moving Head", {}, { { "Pan", 128 }, { "PanFine" }, { "Tilt", 128 }, { "TiltFine" }, { "Dimmer" }, { "Shutter1Strobe", 8 }, { "Color1" }, { "Gobo1" } }).wasOk(), "Eigene Lampe");
    expect (light.add (key, T8 ("8 Kanäle"), "Kopf", 2, 2, 1).wasOk(), "Eigene Lampe patchen");
    expect (light.add ("builtin:dimmer", "1 Kanal", "Doppelt", 1, 1, 3).wasOk(), "Doppelte Adresse");

    const auto ma = dir.getChildFile ("ma-bibliothek");
    ma.createDirectory();
    const auto maFile = ma.getChildFile ("test@farbspot@std.xml");
    maFile.replaceWithText ("<MA><FixtureType name=\"Farbspot\" mode=\"Std\"><manufacturer>Test</manufacturer><Modules><Module><ChannelType attribute=\"DIM\" coarse=\"1\"/>"
                            "<ChannelType attribute=\"COLORRGB1\" coarse=\"2\"/><ChannelType attribute=\"COLORRGB2\" coarse=\"3\"/><ChannelType attribute=\"COLORRGB3\" coarse=\"4\"/></Module></Modules></FixtureType></MA>");
    juce::String maKey;
    expect (light.importFixture (maFile, maKey).wasOk() && light.findType (maKey) != nullptr && light.removeType (maKey).wasOk(), "MA-Import");

    LightView view (r, light, app.settings);
    view.setSize (1060, 736);
    auto* table = findChild<juce::TableListBox> (view);
    auto* colour = findChild<juce::Component> (view, [] (auto& c) { return c.getName() == "Farbe"; });
    auto* position = findChild<juce::Component> (view, [] (auto& c) { return c.getName() == "Position"; });
    if (table == nullptr || colour == nullptr || position == nullptr) return expect (false, "Bedienelemente nicht gefunden");
    const auto click = [] (juce::Component& c, float x, float y) { const juce::Point<float> p (x * (float) c.getWidth(), y * (float) c.getHeight()); c.mouseDown (mouseAt (c, p, p)); c.mouseUp (mouseAt (c, p, p)); };
    const auto settle = [&] { r.dispatchChanges(); pumpMessages (60); r.dispatchChanges(); };

    table->selectRow (8);
    settle();
    expect (position->isEnabled() && ! colour->isEnabled(), "Position nur mit Pan/Tilt");
    click (*position, 0.75f, 0.25f);
    settle();
    expect (std::abs (*light::getParameter (light.getFixtures()[8], 8) - 0.75) < 0.02 && std::abs (*light::getParameter (light.getFixtures()[8], 9) - 0.75) < 0.02, "Positionsfeld");
    expect (light.getFixtures()[9].values[0] == 0x8000, "Nicht gewaehlte Lampe veraendert");
    checkTree (view, "Lichtfenster", errors);
    expect (savePng (view, dir.getChildFile ("licht-kopf.png")), "Screenshot");

    table->deselectAllRows();
    table->selectRangeOfRows (0, 7);
    settle();
    expect (light.getSelection().size() == 8, "Mehrfachauswahl");
    r.get ("light.sel.dimmer").set (0.8);
    click (*colour, 0.01f, 0.01f);
    settle();
    const auto& par = light.getFixtures()[7];
    expect (par.values[0] == 204 && par.values[2] == 255 && par.values[3] < 30, "Farbfeld");
    view.setSize (1240, 816);
    settle();
    checkTree (view, "Lichtfenster gross", errors);
    expect (savePng (view, dir.getChildFile ("licht-steuern.png")), "Screenshot");
    table->selectRow (8);
    settle();
    if (auto* button = findChild<juce::TextButton> (view, [] (auto& b) { return b.getButtonText() == T8 ("Hinzufügen"); })) button->onClick();
    expect (light.getFixtures().size() == 12 && light.getProblem (light.getFixtures().back()).isEmpty(), "Weitere Lampe landet nicht auf einem freien Platz");
    view.showTab (5);
    settle();
    expect (savePng (view, dir.getChildFile ("licht-bibliothek.png")), "Screenshot");
    // Mit installierter grandMA2 onPC deren echte Bibliothek, sonst bleibt die Taste aus
    if (auto* button = findChild<juce::TextButton> (view, [] (auto& b) { return b.getButtonText().startsWith ("MA2"); }); button != nullptr && button->isEnabled())
    {
        const auto start = juce::Time::getMillisecondCounterHiRes();
        button->onClick();
        juce::Logger::writeToLog ("MA2-Bibliothek geoeffnet in " + juce::String (juce::Time::getMillisecondCounterHiRes() - start, 0) + " ms");
        auto* browser = findChild<juce::Component> (view, [] (auto& c) { return c.getName() == "MA2-Bibliothek"; });
        auto* search = browser != nullptr ? findChild<juce::TextEditor> (*browser) : nullptr;
        if (search == nullptr) return expect (false, "Suche fehlt");
        search->setText ("cameo auro", false);
        search->onTextChange();
        settle();
        expect (savePng (view, dir.getChildFile ("licht-ma-bibliothek.png")), "Screenshot");
    }
    view.showTab (6);
    settle();
    expect (savePng (view, dir.getChildFile ("licht-verbindung.png")), "Screenshot");
    auto* protocol = findChild<juce::ComboBox> (view, [] (auto& c) { return c.getText() == "Art-Net"; });
    expect (protocol != nullptr, "Protokollauswahl fehlt");
    if (protocol != nullptr)
    {
        const auto searching = [&] { return findChild<juce::TextButton> (view, [] (auto& b) { return b.getButtonText() == "Node suchen" && b.isVisible(); }) != nullptr; };
        expect (searching(), "Node suchen fehlt bei Art-Net");
        protocol->setSelectedId (2, juce::sendNotificationSync);
        settle();
        expect (light.getConfig().sacn && ! searching(), "Node suchen erscheint bei sACN");
        checkTree (view, "Verbindung sACN", errors);
        expect (savePng (view, dir.getChildFile ("licht-verbindung-sacn.png")), "Screenshot");
        protocol->setSelectedId (1, juce::sendNotificationSync);
        settle();
        expect (searching(), "Node suchen kommt nicht zurueck");
    }

    // Show: über die echten Tasten speichern, abrufen, starten
    view.showTab (1);
    settle();
    const auto button = [&] (const juce::String& text, int skip = 0) { return findChild<juce::TextButton> (view, [&text, skip] (auto& b) mutable { return b.getButtonText() == text && b.isVisible() && skip-- == 0; }); };
    const auto press = [&] (const juce::String& id) { r.get (id).set (1.0); settle(); r.get (id).set (0.0); settle(); };
    const auto store = [&] (const juce::String& id) { r.get ("light.store").set (1.0); settle(); press (id); };
    std::vector<int> pars;
    for (int i = 0; i < 8; ++i) pars.push_back (light.getFixtures()[(size_t) i].id);
    light.select (pars);
    store ("light.group.1");
    light.renameGroup (0, "PARs");
    const std::array<std::pair<const char*, std::array<double, 3>>, 5> palette { { { "Rot", { 1, 0, 0 } }, { "Amber", { 1, 0.5, 0 } }, { "Gruen", { 0, 1, 0 } }, { "Cyan", { 0, 1, 1 } }, { "Magenta", { 1, 0, 1 } } } };
    r.get ("light.store.kind").set (2.0);
    for (int i = 0; i < 5; ++i)
    {
        for (int c = 0; c < 3; ++c) r.get (lightParameterId (2 + c)).set (palette[(size_t) i].second[(size_t) c]);
        settle();
        store (lightSlotId ("preset", i));
        light.renamePreset (i, i == 2 ? T8 ("Grün") : juce::String (palette[(size_t) i].first));
    }
    r.get ("light.sel.dimmer").set (1.0);
    settle();
    for (int i = 0; i < 5; ++i)
    {
        press (lightSlotId ("preset", i));
        store ("light.exec.1.go");
        light.editCue (0, i, light.getPreset (i).name, 0.3, 1.5);
    }
    light.editExecutor (0, "Farbwechsel", 1.0, true);
    if (auto* list = findChild<juce::TableListBox> (view)) list->selectRow (1);
    settle();
    auto* cueField = findChild<juce::TextEditor> (view, [&] (auto& e) { return e.getText() == light.getPreset (1).name; });
    if (cueField == nullptr) return expect (false, "Cue-Feld fehlt");
    cueField->setText ("Geaendert", false);      // mitten im Tippen auf einen anderen Executor und zurück
    for (const auto* target : { "2  leer", "1  Farbwechsel" })
        if (auto* strip = findChild<juce::Component> (view, [target] (auto& c) { return c.getName() == target; })) click (*strip, 0.5f, 0.05f);
        else expect (false, "Executor nicht gefunden");
    expect (light.getExecutor (0).cues[1].name == "Geaendert" && light.getExecutor (0).cues[0].name == light.getPreset (0).name, "Eingabe landet im falschen Cue");
    light.editCue (0, 1, light.getPreset (1).name, 0.3, 1.5);
    expect (light.getExecutor (0).cues.size() == 5, "Cues ueber die Tasten speichern");
    press ("light.clear");
    r.get ("light.store").set (1.0);
    settle();
    expect (button ("+ CUE") != nullptr, "Speichern zeigt die Ziele nicht an");
    light.select ({ pars[0], pars[1] });
    checkTree (view, "Show", errors);
    expect (savePng (view, dir.getChildFile ("licht-show-speichern.png")), "Screenshot");
    click (*findChild<juce::Component> (view, [] (auto& c) { return dynamic_cast<BoundButton*> (&c) != nullptr && c.getName() == "PARs"; }), 0.5f, 0.5f);
    settle();
    expect (! r.get ("light.store").isOn(), "Speichern bleibt an");
    const auto answer = [&] (const juce::String& text)
    {
        auto* dialog = juce::ModalComponentManager::getInstance()->getModalComponent (0);
        auto* choice = dialog != nullptr ? findChild<juce::TextButton> (*dialog, [&text] (auto& b) { return b.getButtonText() == text; }) : nullptr;
        if (choice == nullptr) return expect (false, "Rueckfrage fehlt");
        choice->triggerClick();
        pumpMessages (200);
        settle();
    };
    expect (light.getGroup (0).ids.size() == 8, "Ueberschrieben ohne Rueckfrage");
    answer ("Abbrechen");
    expect (light.getGroup (0).ids.size() == 8, "Abbrechen ueberschreibt");
    light.select ({ pars[0], pars[1] });
    store ("light.group.1");
    answer (T8 ("Überschreiben"));
    expect (light.getGroup (0).ids.size() == 2 && light.getGroup (0).name == "PARs", "Ueberschreiben nach Rueckfrage");
    light.select (pars);
    light.storeGroup (0, true);
    press ("light.group.1");
    if (auto* go = button ("GO")) click (*go, 0.5f, 0.5f);
    settle();
    expect (light.isRunning (0), "GO startet nicht");
    pumpMessages (500);
    settle();
    expect (light.getFixtures()[0].values[0] == 255 && light.getFixtures()[0].values[2] == 255, "Cue nach dem Fade nicht erreicht");
    pumpMessages (1700);
    settle();
    expect (light.getExecutor (0).current > 0, "Folge laeuft nicht weiter");
    view.setSize (1060, 736);
    settle();
    checkTree (view, "Show klein", errors);
    expect (savePng (view, dir.getChildFile ("licht-show-klein.png")), "Screenshot");
    view.setSize (1240, 816);
    settle();
    expect (savePng (view, dir.getChildFile ("licht-show.png")), "Screenshot");
    press ("light.exec.1.off");
    pumpMessages (1300);
    settle();
    expect (! light.isRunning (0) && light.getFixtures()[0].values[0] == 0, "Aus");

    // Phaser: Vorgabe über die Show-Seite starten, auf der Phaser-Seite ansehen und ändern
    light.select (pars);
    r.get ("light.sel.dimmer").set (1.0);
    settle();
    press ("light.phaser.9");
    expect (light.isPhaserOn (8), "Regenbogen startet nicht");
    std::set<juce::uint32> reds;
    for (int i = 0; i < 40 && reds.size() < 5; ++i) { pumpMessages (120); reds.insert (light.getFixtures()[0].values[2]); }
    expect (reds.size() > 4, "Regenbogen steht still");
    expect (savePng (view, dir.getChildFile ("licht-show.png")), "Screenshot");
    view.showTab (2);
    settle();
    auto* pool = findChild<juce::ListBox> (view);
    if (pool == nullptr) return expect (false, "Phaserliste fehlt");
    for (const int i : { 12, 8 })
    {
        pool->selectRow (i);
        settle();
        checkTree (view, "Phaser " + juce::String (i + 1), errors);
        expect (savePng (view, dir.getChildFile ("licht-phaser-" + juce::String (i + 1) + ".png")), "Screenshot");
    }
    // Verlauf mit der Maus: Zwischenpunkt setzen, ziehen und wieder zuruecknehmen
    if (auto* editor = findChild<CurveEditor> (view); editor == nullptr) expect (false, "Verlauf fehlt");
    else
    {
        const auto old = light.getPhaser (8);
        const auto event = [&] (juce::Point<float> at, juce::Point<float> from, bool dragged)
        {
            return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, juce::ModifierKeys (juce::ModifierKeys::leftButtonModifier), 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, editor, editor,
                                     juce::Time::getCurrentTime(), from, juce::Time::getCurrentTime(), 1, dragged);
        };
        const auto a = editor->pointAt (0), b = editor->pointAt (1);
        const juce::Point<float> middle { (a.x + b.x) * 0.5f, (float) editor->getHeight() * 0.5f };
        editor->mouseDoubleClick (event (middle, middle, false));
        settle();
        expect (light.getPhaser (8).steps.size() == old.steps.size() + 1, "Doppelklick setzt keinen Zwischenpunkt");
        const auto from = editor->pointAt (1), to = from + juce::Point<float> (17.0f, -30.0f);
        const double value = light.getPhaser (8).steps[1].values.at (editor->getParameter());
        editor->mouseDown (event (from, from, false));
        editor->mouseDrag (event (to, from, true));
        editor->mouseUp (event (to, from, true));
        settle();
        expect (editor->pointAt (1).getDistanceFrom (to) < 8.0f && light.getPhaser (8).steps[1].values.at (editor->getParameter()) > value, "Ziehen bewegt den Punkt nicht");
        expect (savePng (view, dir.getChildFile ("licht-verlauf.png")), "Screenshot");
        light.setPhaser (8, old, true);
        settle();
    }
    if (auto* add = button ("+")) { add->onClick(); settle(); }
    expect (light.getPhaser (8).steps.size() == 7, "Schritt anhaengen");
    if (auto* choice = findChild<juce::ComboBox> (view, [] (auto& c) { return c.getText() == T8 ("vorwärts"); })) choice->setSelectedId (2, juce::sendNotificationSync);
    settle();
    expect (light.getPhaser (8).direction == light::Direction::backward && light.isPhaserOn (8), "Richtung aendern");
    if (auto* slider = findChild<juce::Slider> (view, [] (auto& s) { return s.isEnabled() && s.getMaximum() > 719.0; })) slider->setValue (90.0, juce::sendNotificationSync);
    settle();
    expect (std::abs (light.getPhaser (8).spread - 0.25) < 0.001, "Phase aendern");
    if (auto* b = button ("Kopieren")) { b->onClick(); settle(); }
    expect (light.getPhaser (16).name == "Regenbogen Kopie" && pool->getSelectedRow() == 16, "Phaser kopieren");
    pool->selectRow (18);
    settle();
    checkTree (view, "Phaser leer", errors);
    view.setSize (1060, 736);
    pool->selectRow (3);
    settle();
    checkTree (view, "Phaser klein", errors);
    expect (savePng (view, dir.getChildFile ("licht-phaser-klein.png")), "Screenshot");
    pool->selectRow (light::firstSoundPhaser + 1);
    settle();
    checkTree (view, "Phaser nach Sound", errors);
    expect (savePng (view, dir.getChildFile ("licht-phaser-sound.png")), "Screenshot");
    auto* source = findChild<juce::ComboBox> (view, [] (auto& c) { return c.getText() == "Gesamter Sound"; });
    expect (source != nullptr, "Antrieb fehlt");
    if (source != nullptr) source->setSelectedId (2, juce::sendNotificationSync);
    settle();
    expect (light.getPhaser (light::firstSoundPhaser + 1).drive == light::Drive::bass, "Antrieb aendern");
    press ("light.clear");

    // Layout: aufbauen, mit der Maus anordnen, bedienen; Macro über die Seite Macros
    light.renameGroup (0, "PARs");
    view.setSize (1240, 816);
    view.showTab (3);
    settle();
    auto* page = findChild<LayoutPage> (view);
    auto* canvas = findChild<juce::Component> (view, [] (auto& c) { return c.getName() == "Layout" && c.isOpaque(); });
    if (page == nullptr || canvas == nullptr) return expect (false, "Layoutseite fehlt");
    expect (savePng (view, dir.getChildFile ("licht-layout-leer.png")), "Screenshot");
    if (auto* b = button ("BEARBEITEN")) { b->onClick(); settle(); }
    light.select (pars);
    if (auto* b = button ("+ Lampen")) { b->onClick(); settle(); }
    expect (light.getLayout (0).items.size() == pars.size(), "Lampen ins Layout");
    const auto drag = [&] (juce::Point<float> a, juce::Point<float> b)
    {
        const float s = juce::jmin ((float) canvas->getWidth() / light::layoutWidth, (float) canvas->getHeight() / light::layoutHeight);
        const juce::Point<float> o (((float) canvas->getWidth() - light::layoutWidth * s) * 0.5f, ((float) canvas->getHeight() - light::layoutHeight * s) * 0.5f);
        a = a * s + o; b = b * s + o;
        const auto now = juce::Time::getCurrentTime();
        const auto event = [&] (juce::Point<float> p, bool moved) { return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), p, juce::ModifierKeys::leftButtonModifier, juce::MouseInputSource::defaultPressure, 0.0f, 0.0f, 0.0f, 0.0f, canvas, canvas, now, a, now, 1, moved); };
        canvas->mouseDown (event (a, false));
        if (a != b) canvas->mouseDrag (event (b, true));
        canvas->mouseUp (event (b, a != b));
        settle();
    };
    const auto first = light.getLayout (0).items[0].area.getCentre();
    drag (first, first + juce::Point<float> (300.0f, 400.0f));          // alle acht sind noch gewählt
    expect (std::abs (light.getLayout (0).items[7].area.getX() - light.getLayout (0).items[0].area.getX() - 700.0f) < 1.0f && std::abs (light.getLayout (0).items[0].area.getCentreX() - first.x - 300.0f) < 1.0f, "Lampen gemeinsam verschieben");
    canvas->keyPressed (juce::KeyPress ('z', juce::ModifierKeys::ctrlModifier, 0));
    settle();
    expect (std::abs (light.getLayout (0).items[0].area.getCentreX() - first.x) < 1.0f, "Rueckgaengig");
    canvas->keyPressed (juce::KeyPress ('a', juce::ModifierKeys::ctrlModifier, 0));
    canvas->keyPressed (juce::KeyPress (juce::KeyPress::downKey));
    settle();
    expect (std::abs (light.getLayout (0).items[0].area.getCentreY() - first.y - 10.0f) < 0.1f, "Pfeiltaste");
    light.setMacro (0, { "Show auf", { { "light.group.1", 1.0, 0.0 }, { "light.preset.3", 1.0, 0.3 }, { "light.phaser.4", 1.0, 0.0 } } });
    auto designed = light.getLayout (0);
    for (int i = 0; i < 8; ++i) designed.items[(size_t) i].area.setPosition (420.0f + 95.0f * (float) i, 60.0f + 14.0f * std::abs (3.5f - (float) i));
    light.setLayout (0, designed);
    settle();
    {
        juce::Image picture (juce::Image::RGB, 640, 360, true, juce::SoftwareImageType());
        juce::Graphics g (picture);
        g.setGradientFill ({ juce::Colour (0xff1d2a44), 0.0f, 0.0f, juce::Colour (0xff3a2140), 640.0f, 360.0f, false });
        g.fillAll();
        const auto f = dir.getChildFile ("buehne.png");
        f.deleteFile();
        juce::FileOutputStream out (f);
        juce::PNGImageFormat().writeImageToStream (picture, out);
    }
    drag ({ 1500.0f, 800.0f }, { 1500.0f, 800.0f });                    // Auswahl aufheben
    page->addImage (dir.getChildFile ("buehne.png"));
    const std::pair<const char*, juce::uint32> keys[] { { "light.group.1", 0 }, { "light.preset.1", 0 }, { "light.preset.2", 0 }, { "light.phaser.4", 0xff7d4cc4 }, { "light.exec.1.go", 0xff3b9b4a }, { "light.exec.1.flash", 0xffd97a26 },
                                                        { "light.macro.1", 0xff3468c9 }, { "light.blackout", 0xffc83a3a }, { "light.exec.1.fader", 0 }, { "light.master", 0 } };
    for (auto& [id, argb] : keys) { page->addControl (id); settle(); }
    designed = light.getLayout (0);
    expect (designed.items.size() == 19, "Elemente hinzufuegen");
    for (size_t i = 9; i < designed.items.size(); ++i)
    {
        designed.items[i].colour = keys[i - 9].second;
        designed.items[i].area = i < 17 ? juce::Rectangle<float> (60.0f + 185.0f * (float) (i - 9), 700.0f, 170.0f, 110.0f) : juce::Rectangle<float> (60.0f + 100.0f * (float) (i - 17), 400.0f, 80.0f, 270.0f);
    }
    designed.items[13].image = designed.items[8].image;
    designed.items.push_back ({ light::ItemKind::text, 0, {}, { 60.0f, 20.0f, 330.0f, 60.0f }, "Club links", 0, {} });
    designed.name = "Club";
    light.setLayout (0, designed);
    settle();
    checkTree (view, "Layout bearbeiten", errors);
    expect (savePng (view, dir.getChildFile ("licht-layout-bearbeiten.png")), "Screenshot");
    if (auto* b = button ("BEARBEITEN")) { b->onClick(); settle(); }

    // Bedienen: Rahmen von rechts nach links kehrt die Reihenfolge um, Tasten wirken wie auf der Show-Seite
    drag ({ 1300.0f, 200.0f }, { 400.0f, 30.0f });
    expect (light.getSelection().size() == 8 && light.getSelection().front() == pars.back(), "Rahmen waehlt Lampen in Zugrichtung");
    expect (light.getLayout (0) == designed, "Bedienen verschiebt etwas");
    drag (designed.items[2].area.getCentre(), designed.items[2].area.getCentre());
    expect (light.getSelection() == std::vector<int> { pars[2] }, "Klick waehlt eine Lampe");
    press ("light.clear");
    auto* go = findChild<BoundButton> (*canvas, [] (auto& b) { return b.getName() == "Show auf"; });
    if (go == nullptr) return expect (false, "Macro-Taste fehlt");
    click (*go, 0.5f, 0.5f);
    settle();
    expect (light.isMacroRunning (0) || light.getSelection().size() == 8, "Macro-Taste");
    for (int i = 0; i < 8; ++i) settle();
    expect (! light.isMacroRunning (0) && light.getSelection().size() == 8 && light.isPhaserOn (3), "Macro laeuft nicht durch");
    press ("light.phaser.4");
    r.get ("light.sel.dimmer").set (1.0);
    settle();
    press ("light.phaser.9");
    expect (light.getFixtures()[0].values[0] == 255, "Lampen dunkel");
    settle();
    checkTree (view, "Layout", errors);
    expect (savePng (view, dir.getChildFile ("licht-layout.png")), "Screenshot");
    // Eine Taste, die das Layout wechselt, verschwindet beim Drücken und darf trotzdem nicht hängen bleiben
    auto jump = light.getLayout (0);
    jump.items.push_back ({ light::ItemKind::control, 0, "light.layout.2", { 1400.0f, 100.0f, 100.0f, 60.0f }, "Weiter", 0, {} });
    light.setLayout (0, jump);
    settle();
    if (auto* next = findChild<BoundButton> (*canvas, [] (auto& b) { return b.getName() == "Weiter"; }))
    {
        next->setState (juce::Button::buttonDown);
        settle();
        expect (light.getShownLayout() == 1 && ! r.get ("light.layout.2").isOn(), "Layout-Taste haengt");
    }
    else expect (false, "Layout-Taste fehlt");
    press ("light.layout.1");
    view.setSize (1060, 736);
    if (auto* b = button ("BEARBEITEN")) { b->onClick(); settle(); }
    checkTree (view, "Layout klein", errors);
    expect (savePng (view, dir.getChildFile ("licht-layout-klein.png")), "Screenshot");
    if (auto* b = button ("BEARBEITEN")) { b->onClick(); settle(); }

    view.showTab (4);
    settle();
    if (auto* macros = findChild<MacroPage> (view))
    {
        macros->addStep ("light.sel.dimmer");
        macros->addStep ("light.follow");
        settle();
        expect (light.getMacro (0).steps.size() == 5, "Macro-Schritt hinzufuegen");
        if (auto* e = findChild<juce::TextEditor> (*macros, [] (auto& x) { return x.isEnabled() && x.getTooltip().startsWith ("Sekunden"); })) { e->setText ("1,5", false); e->onReturnKey(); }
        settle();
        const auto& s = light.getMacro (0).steps;
        expect (std::any_of (s.begin(), s.end(), [] (auto& x) { return juce::exactlyEqual (x.wait, 1.5) && x.control == "light.follow"; }), "Macro-Pause");
        checkTree (view, "Macros", errors);
        expect (savePng (view, dir.getChildFile ("licht-macros.png")), "Screenshot");
        macros->show (5);
        settle();
        checkTree (view, "Macro leer", errors);
    }
    else expect (false, "Macro-Seite fehlt");
    press ("light.clear");

    if (const auto track = app.loader.getTrack (0); track != nullptr && track->libraryId != 0)
    {
        const auto id = track->libraryId;
        SongLightEditor editor (app.audio, id);
        auto* addLight = findChild<juce::TextButton> (editor, [] (auto& b) { return b.getButtonText().startsWith ("Einsatz"); });
        if (addLight == nullptr) return expect (false, "Songlicht");
        addLight->onClick();
        addLight->onClick();
        if (auto* s = findChild<juce::Slider> (editor)) s->setValue (12.5, juce::sendNotificationSync);
        settle();
        const auto lights = app.library.getLights (id);
        expect (lights.size() == 2 && std::abs (lights.back().offset - 12.5) < 0.001 && lights.back().cue == light.getExecutor (0).cues[0].id, "Songlicht speichern");
        checkTree (editor, "Songlicht", errors);
        expect (savePng (editor, dir.getChildFile ("licht-song.png")), "Screenshot");
        app.library.setLights (id, {});
        expect (app.library.getLights (id).empty(), "Songlicht loeschen");
    }
    else expect (false, "Kein Track fuer das Songlicht geladen");
}

int runUiSelfTest (AppContext& app, const juce::File& dir)
{
    // Laufzeitfehler sollen den Test abbrechen, nicht auf einen Dialog warten.
    _set_error_mode (_OUT_TO_STDERR);
    _set_abort_behavior (0, _WRITE_ABORT_MSG);
   #if JUCE_DEBUG
    _CrtSetReportHook2 (_CRT_RPTHOOK_INSTALL, [] (int kind, char* text, int*) -> int
    {
        if (kind == _CRT_WARN) return FALSE;
        std::fputs (text, stderr);
        std::_Exit (3);
    });
   #endif

    juce::StringArray errors;
    dir.createDirectory();
    auto& r = app.registry;
    int checked = 0;

    {
        loadTestTracks (app, dir, errors);
        MainComponent main (r, app.settings, app.audio);
        static const char* const flags[] { "ui.fourdecks", "ui.show.mixer", "ui.show.effects", "ui.show.library", "ui.show.video", "ui.show.waves" };
        const juce::Point<int> sizes[] { { minWindowWidth, minWindowHeight }, { 1366, 768 }, { 1920, 1080 }, { 3840, 2160 } };

        for (auto size : sizes)
            for (int bits = 0; bits < 64; ++bits)
            {
                for (int i = 0; i < 6; ++i)
                    r.get (flags[i]).set ((bits >> i) & 1);
                r.dispatchChanges();
                main.setSize (size.x, size.y);

                main.updateDisplays();
                const auto context = juce::String (size.x) + "x" + juce::String (size.y) + "-" + juce::String (bits);
                checkTree (main, context, errors);
                ++checked;
                if (bits == 46 || bits == 63)
                    if (! savePng (main, dir.getChildFile ("ui-" + juce::String (size.x) + (bits == 63 ? "-alles.png" : "-standard.png"))))
                        errors.add (context + ": Screenshot fehlgeschlagen");
            }

        // Wellenformen untereinander: anderes Songtempo, per Pitch angeglichen, dazu ein stehendes Deck
        for (auto* id : { "ui.fourdecks", "ui.show.waves" }) r.get (id).set (1.0);
        const auto second = app.loader.getTrack (1);
        const double songTempo = second != nullptr ? second->meta.bpm.load() : 0.0;
        if (second != nullptr) second->meta.bpm = songTempo / 1.05;
        r.get (deckId (1, "pitch")).set (0.05 / 0.08);
        r.get (deckId (2, "play")).set (0.0);
        r.dispatchChanges();
        runEngine (app, 20);
        main.setSize (1920, 1080);
        main.updateDisplays();
        if (auto* waves = findChild<ParallelWaves> (main); waves == nullptr || ! waves->isVisible() || ! savePng (*waves, dir.getChildFile ("wellen.png")))
            errors.add ("Wellenformen untereinander fehlen");
        if (second != nullptr) second->meta.bpm = songTempo;
        r.get (deckId (1, "pitch")).set (0.0);
        r.get (deckId (2, "play")).set (1.0);
        r.get ("ui.fourdecks").set (0.0);
        r.dispatchChanges();
        runEngine (app, 20);
        // Decktasten: nur A und B, je Druck einmal
        pumpMessages (60);
        for (const auto& [key, deck] : { std::pair { 'w', 0 }, { 's', 1 } })
        {
            auto& a = r.get (deckId (deck, "play"));
            auto& b = r.get (deckId (1 - deck, "play"));
            const bool wasA = a.isOn(), wasB = b.isOn();
            const bool used = main.keyPressed (juce::KeyPress (key)) && main.keyPressed (juce::KeyPress (key));     // zweites Mal = Tastenwiederholung
            if (! used || a.isOn() == wasA || b.isOn() != wasB) errors.add (juce::String ("Decktaste ") + key);
            a.set (wasA ? 1.0 : 0.0);
        }
        for (const auto& [key, deck, id] : { std::tuple { 'q', 0, "cue" }, { 'a', 1, "cue" }, { 'e', 0, "bar.forward" }, { 'r', 0, "bar.back" }, { 'd', 1, "bar.forward" }, { 'f', 1, "bar.back" } })
        {
            auto& c = r.get (deckId (deck, id));
            const auto count = c.pressCount();
            if (! main.keyPressed (juce::KeyPress (key)) || c.pressCount() != count + 1 || ! c.isOn()) errors.add (juce::String ("Decktaste ") + key);
            r.dispatchChanges();                // der Button leuchtet auf und darf die gehaltene Taste nicht loslassen
            if (! c.isOn()) errors.add (juce::String ("Decktaste wird nicht gehalten: ") + key);
            c.set (0.0);
            r.dispatchChanges();
        }
        if (! main.keyPressed (juce::KeyPress (juce::KeyPress::leftKey, juce::ModifierKeys::shiftModifier, 0)) && r.get ("ui.show.library").isOn()) errors.add ("Umschalt+Links");
        for (const auto& [key, deck] : { std::pair { 'q', 0 }, { 'a', 1 } })
        {
            pumpMessages (60);
            auto& cueKey = r.get (deckId (deck, "cue"));
            const auto count = cueKey.pressCount();
            const juce::KeyPress press (key, juce::ModifierKeys::ctrlModifier, 0);
            auto* list = findChild<LibraryPanel> (main);        // Strg+A kommt bei der Liste an, bevor sie alles auswählt
            const bool used = key == 'a' ? list != nullptr && static_cast<juce::KeyListener*> (list)->keyPressed (press, list) : main.keyPressed (press);
            if (r.get ("ui.show.library").isOn() && ! used) errors.add (juce::String ("Laden mit Strg+") + key);
            if (cueKey.pressCount() != count) errors.add ("Strg-Taste wirkt wie die Decktaste");
        }
        if (! main.keyPressed (juce::KeyPress ('0', juce::ModifierKeys::ctrlModifier, 0)) || r.get ("ui.show.waves").isOn())
            errors.add ("Strg+0 schaltet die Wellenformen nicht um");
        r.get ("ui.show.waves").set (1.0);
        r.dispatchChanges();

        checkKeyboard (app, main, dir, errors);

        // Tastenkürzel über den echten Eingabeweg
        const bool before = r.get ("ui.show.mixer").isOn();
        if (! main.keyPressed (juce::KeyPress ('2', juce::ModifierKeys::ctrlModifier, 0)) || r.get ("ui.show.mixer").isOn() == before)
            errors.add ("Strg+2 schaltet den Mixer nicht um");

        r.get ("ui.show.library").set (1.0);
        r.dispatchChanges();
        for (int c = 2; c >= 0; --c)
        {
            r.get ("ui.wave.colours").set (c);
            r.dispatchChanges();
            savePng (main, dir.getChildFile ("ui-parallel-" + juce::String (c) + ".png"));
        }
        r.get ("ui.show.waves").set (0.0);      // die Wellenform im Deck bedienen
        r.dispatchChanges();
        checkInteraction (app, main, errors);

        checkControllers (app, main, dir, errors);

        checkVideo (app, main, dir, errors);

        checkLight (app, dir, errors);

        GridEditor grid (app.audio, 0);
        if (! savePng (grid, dir.getChildFile ("grid.png")))
            errors.add ("Screenshot des Grid-Editors fehlgeschlagen");
    }

    SettingsView view (r, app.audio, app.settings);
    if (! savePng (view, dir.getChildFile ("einstellungen.png")))
        errors.add ("Screenshot der Einstellungen fehlgeschlagen");
    view.showTab (2);
    auto external = app.devices.getConfig();
    external.routing.external = true;
    app.devices.apply (external);
    pumpMessages (50);
    checkTree (view, "Audio-Seite extern", errors);
    if (! savePng (view, dir.getChildFile ("einstellungen-audio-extern.png")))
        errors.add ("Screenshot der Einstellungen fehlgeschlagen");
    external.routing.external = false;
    app.devices.apply (external);
    pumpMessages (50);
    checkTree (view, "Audio-Seite", errors);
    if (! savePng (view, dir.getChildFile ("einstellungen-audio.png")))
        errors.add ("Screenshot der Einstellungen fehlgeschlagen");

    view.showTab (6);
    if (app.library.addFolder (dir).failed())
        errors.add ("Musikordner laesst sich nicht hinzufuegen");
    for (const auto end = juce::Time::getMillisecondCounter() + 20000; app.library.isChecking() && juce::Time::getMillisecondCounter() < end;)
        pumpMessages (20);
    pumpMessages (50);
    if (app.library.getFolders().empty() || app.library.getFolders()[0].tracks != AudioEngine::numDecks || app.library.size() != AudioEngine::numDecks)
        errors.add ("Musikordner: Tracks falsch gezaehlt");
    checkTree (view, "Bibliothek-Seite", errors);
    if (! savePng (view, dir.getChildFile ("einstellungen-bibliothek.png")))
        errors.add ("Screenshot der Einstellungen fehlgeschlagen");

    view.showTab (7);
    if (! savePng (view, dir.getChildFile ("einstellungen-titelanzeige.png")))
        errors.add ("Screenshot der Einstellungen fehlgeschlagen");

    view.showTab (7);
    pumpMessages (50);
    checkTree (view, "Video-Seite", errors);
    if (! savePng (view, dir.getChildFile ("einstellungen-video.png")))
        errors.add ("Screenshot der Einstellungen fehlgeschlagen");

    view.showTab (6);
    if (auto* list = findChild<juce::TableListBox> (view, [] (auto& t) { return t.getHeader().getNumColumns (false) == 3; }))
        list->selectRow (2);
    else
        errors.add ("Controller-Seite ohne Zuordnungstabelle");
    checkTree (view, "Controller-Seite", errors);
    if (! savePng (view, dir.getChildFile ("einstellungen-controller.png")))
        errors.add ("Screenshot der Einstellungen fehlgeschlagen");

    dir.getChildFile ("report.txt").replaceWithText (juce::String (checked) + " Ansichten geprueft, " + juce::String (errors.size())
                                                     + " Fehler\n" + errors.joinIntoString ("\n"));
    return errors.size();
}
}
