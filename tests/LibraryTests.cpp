#include "Rig.h"
#include <iostream>
#include "audio/AudioDecoder.h"
#include "audio/TrackLoader.h"
#include "core/Musical.h"
#include "library/MusicLibrary.h"

using namespace dj;
using namespace testing;

struct LibraryTests : juce::UnitTest
{
    LibraryTests() : UnitTest ("MusicLibrary") {}

    static bool waitFor (const std::function<bool()>& condition, int ms = 20000)
    {
        const auto end = juce::Time::getMillisecondCounter() + (juce::uint32) ms;
        while (! condition() && juce::Time::getMillisecondCounter() < end)
            juce::MessageManager::getInstance()->runDispatchLoopUntil (10);
        return condition();
    }

    static void writeTone (const juce::File& f, double bpm, const juce::String& title, const juce::String& artist)
    {
        f.getParentDirectory().createDirectory();
        std::unique_ptr<juce::OutputStream> stream = f.createOutputStream();
        juce::OggVorbisAudioFormat ogg;
        juce::WavAudioFormat wav;
        juce::AudioFormat& format = f.hasFileExtension ("ogg") ? (juce::AudioFormat&) ogg : wav;
        std::unordered_map<juce::String, juce::String> tags;
        if (title.isNotEmpty()) { tags["id3title"] = title; tags["id3artist"] = artist; }
        auto writer = format.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (44100.0).withNumChannels (2).withBitsPerSample (16).withMetadataValues (tags));
        juce::AudioBuffer<float> b (2, 44100 * 15);
        for (int i = 0; i < b.getNumSamples(); ++i)
        {
            const double p = std::fmod (i / 44100.0, 60.0 / bpm);
            const float v = (float) (0.7 * std::exp (-p * 14.0) * std::sin (pi2 * 60.0 * p) + 0.05 * std::sin (pi2 * 440.0 * i / 44100.0));
            b.setSample (0, i, v); b.setSample (1, i, v);
        }
        writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
    }

    // Eigene Funktion: Zusammen mit runTest() reichte der Stapelspeicher nicht.
    void testTransfer (const juce::File& dir)
    {
        beginTest ("Playlist auf einen anderen PC: andere Pfade, nur Fehlendes kopieren, Cues und Videos kommen mit");
        const auto pc = dir.getChildFile ("pc"), laptop = dir.getChildFile ("laptop"), stick = dir.getChildFile ("stick"), videos = dir.getChildFile ("laptopvideos");
        writeTone (pc.getChildFile ("A/lied.ogg"), 128.0, "Eins", "Anna");
        writeTone (pc.getChildFile ("B/lied.ogg"), 100.0, "Zwei", "Bernd");        // gleicher Dateiname, anderer Song
        writeTone (pc.getChildFile ("Drei.ogg"), 110.0, "Drei", juce::String::fromUTF8 ("Zoë"));
        writeTone (pc.getChildFile ("Vier.ogg"), 90.0, "Vier", "Dora");
        const auto clip = pc.getChildFile ("clip.mp4");
        clip.replaceWithText (juce::String::repeatedString ("kein echtes Video, nur Bytes zum Kopieren ", 5000));
        // Auf dem Laptop: Eins umbenannt in einem anderen Ordner, Drei mit eigenem Cue, unter dem Namen von Zwei ein fremder Song
        laptop.getChildFile ("Musik/tief").createDirectory();
        pc.getChildFile ("A/lied.ogg").copyFileTo (laptop.getChildFile ("Musik/tief/anders benannt.ogg"));
        pc.getChildFile ("Drei.ogg").copyFileTo (laptop.getChildFile ("Musik/Drei.ogg"));
        writeTone (laptop.getChildFile ("Musik/lied.ogg"), 77.0, "Fremd", "Fremd");
        const auto foreign = laptop.getChildFile ("Musik/lied.ogg").getSize();

        using R = MusicLibrary::TransferReport;
        using Kind = MusicLibrary::ExportKind;
        const auto exported = [&] (MusicLibrary& lib, std::int64_t list, const juce::File& target, Kind kind)
        {
            std::optional<R> r;
            lib.exportPlaylist (list, target, kind, [] (auto&) { return juce::File(); }, [&r] (const R& x) { r = x; });
            expect (waitFor ([&] { return r.has_value(); }), "Export: Zeitlimit");
            return r.value_or (R {});
        };
        juce::File file;
        std::vector<std::int64_t> ids;
        {
            MusicLibrary lib (dir.getChildFile ("pc.db"));
            for (auto* path : { "Vier.ogg", "A/lied.ogg", "B/lied.ogg", "Drei.ogg" }) ids.push_back (lib.importNow (pc.getChildFile (path)));
            expect (ids[0] != 0 && ids[1] != 0 && ids[2] != 0 && ids[3] != 0);
            for (size_t i = 0; i < ids.size(); ++i)
            {
                Track t (lib.find (ids[i])->file(), 44100.0, 44100 * 15);
                t.libraryId = ids[i];
                t.meta.bpm = 100.0 + (double) i;
                t.meta.firstBeat = 0.123456;
                t.meta.key = 5;
                t.meta.cue = 1.25;
                t.meta.hotCues[3] = 7.5 + (double) i;
                lib.save (t);
            }
            lib.setNotes (ids[2], juce::String::fromUTF8 ("Zeile 1\nZeile \"2\" ü"), "warm");
            SongVideo v { clip, 2.5, 1.0, 9.0, false };
            v.speed = 1.01;
            v.cuts = { { 3.0, 4.0 } };
            v.fit = SongVideo::Fit::manual;
            lib.setVideos (ids[2], std::vector { v });
            const auto list = lib.createPlaylist (juce::String::fromUTF8 ("Gig: Größe/1"));
            lib.addToPlaylist (list, ids);
            auto r = exported (lib, list, stick, Kind::withVideos);
            file = r.file;
            expect (r.error.isEmpty() && r.problems.isEmpty() && r.songs == 4 && r.copied == 5, r.error + r.problems.joinIntoString (", "));
            expect (file.getParentDirectory().getParentDirectory() == stick && file.existsAsFile());
            const auto folder = file.getParentDirectory();
            expectEquals (folder.findChildFiles (juce::File::findFiles, false, "*.ogg").size(), 4);
            expect (MusicLibrary::findPlaylistFiles (folder) == juce::Array<juce::File> { file } && MusicLibrary::findPlaylistFiles (stick) == juce::Array<juce::File> { file } && MusicLibrary::findPlaylistFiles (pc).isEmpty());
            expectEquals (exported (lib, list, stick, Kind::withVideos).copied, 0, "zweiter Export kopiert erneut");
            expectEquals (exported (lib, list, folder, Kind::songs).copied, 0, "Ordner selbst gewaehlt");
            expectEquals (stick.findChildFiles (juce::File::findDirectories, true).size(), 2, "Ordner im Ordner");
            expect (exported (lib, list, stick, Kind::withVideos).error.isEmpty());
            const auto only = exported (lib, list, dir.getChildFile ("nur.m3u8"), Kind::list);
            expect (only.error.isEmpty() && only.copied == 0 && only.file.getSize() > 0);
        }
        pc.deleteRecursively();                 // der andere PC kennt diese Pfade nicht
        {
            MusicLibrary lib (dir.getChildFile ("laptop.db"));
            const auto one = lib.importNow (laptop.getChildFile ("Musik/tief/anders benannt.ogg")), three = lib.importNow (laptop.getChildFile ("Musik/Drei.ogg"));
            Track own (lib.find (three)->file(), 44100.0, 44100 * 15);
            own.libraryId = three;
            own.meta.bpm = 55.0;
            own.meta.hotCues[0] = 1.0;
            lib.save (own);
            const auto plan = [&] (const juce::File& f, juce::String& error)
            {
                std::shared_ptr<MusicLibrary::ImportPlan> p;
                bool ready = false;
                lib.planImport (f, [&] (auto x, juce::String e) { p = x; error = e; ready = true; });
                expect (waitFor ([&] { return ready; }), "Plan: Zeitlimit");
                return p;
            };
            const auto run = [&] (auto p, bool replace)
            {
                std::optional<R> r;
                lib.runImport (p, laptop.getChildFile ("Musik"), videos, replace, [&r] (const R& x) { r = x; });
                expect (waitFor ([&] { return r.has_value(); }), "Import: Zeitlimit");
                return r.value_or (R {});
            };
            juce::String error;
            auto p = plan (dir.getChildFile ("nur.m3u8"), error);
            expect (p != nullptr && p->count().toCopy == 0 && p->count().missing + p->count().open == 2 && p->list.name == juce::String::fromUTF8 ("Gig: Größe/1"), "nur die Liste: " + error);
            p = plan (file, error);
            expect (p != nullptr && p->count().toCopy + p->count().open == 2 && p->count().missing == 0 && p->videos == 1 && p->existing == 0, error);
            if (p == nullptr) return;
            const auto r = run (p, true);
            expect (r.error.isEmpty() && r.problems.isEmpty() && r.songs == 4 && r.copied == 2 && r.playlist != 0, r.error + r.problems.joinIntoString (", "));
            const auto got = lib.query (MusicLibrary::View::playlist, r.playlist, {}, (MusicLibrary::Column) 0, true);
            expect (got.size() == 4 && got[1] == one && got[3] == three, "Reihenfolge oder Zuordnung");
            if (got.size() != 4) return;
            expect (lib.find (got[0])->path == laptop.getChildFile ("Musik/Vier.ogg").getFullPathName(), "nicht in den festen Musikordner kopiert");
            expect (lib.find (got[2])->file().getFileName() == "lied (2).ogg" && laptop.getChildFile ("Musik/lied.ogg").getSize() == foreign, "fremde Datei ueberschrieben");
            for (size_t i : { 0, 1, 2 })
            {
                auto* t = lib.find (got[i]);
                expect (t->stored.hotCues[3] == 7.5 + (double) i && t->stored.cue == 1.25 && t->stored.bpm == 100.0 + (double) i && t->stored.key == 5, "Cues und Grid");
                expectWithinAbsoluteError (t->stored.firstBeat, 0.123456, 1.0e-9);
            }
            expect (lib.find (three)->stored.hotCues[0] == 1.0 && lib.find (three)->stored.hotCues[3] < 0.0 && lib.find (three)->stored.bpm == 55.0, "eigene Cues ueberschrieben");
            expect (lib.find (got[2])->comment == juce::String::fromUTF8 ("Zeile 1\nZeile \"2\" ü") && lib.find (got[2])->tags == "warm");
            const auto v = lib.getVideos (got[2]);
            expect (v.has_value() && v->size() == 1 && v->front().file == videos.getChildFile ("clip.mp4") && v->front().file.existsAsFile() && v->front().offset == 2.5
                    && v->front().speed == 1.01 && v->front().cuts.size() == 1 && ! v->front().loop && v->front().fit == SongVideo::Fit::manual, "Video");
            expectEquals (laptop.findChildFiles (juce::File::findFiles, true).size(), laptop.findChildFiles (juce::File::findFiles, true, "*.ogg").size(), "Reste vom Kopieren");
            expectEquals (laptop.findChildFiles (juce::File::findDirectories, true).size(), 2, "neuer Ordner entstanden");

            // Noch einmal: nichts kopieren, Playlist ersetzen oder daneben anlegen
            p = plan (file, error);
            expect (p != nullptr && p->count().here == 4 && p->existing == r.playlist);
            if (p == nullptr) return;
            const auto again = run (p, true);
            expect (again.copied == 0 && again.playlist == r.playlist && lib.getPlaylists().size() == 1 && lib.size() == 4);
            expect (run (p, false).playlist != r.playlist && lib.getPlaylists().size() == 2);

            // Andere Tags in der Datei: Der Fingerabdruck passt nicht mehr, Interpret, Titel und Laenge schon.
            const auto text = file.loadFileAsString();
            const auto changed = file.getSiblingFile ("geaendert.m3u8");
            changed.replaceWithText (text.replace ("\"print\":\"", "\"print\":\"x"));
            p = plan (changed, error);
            expect (p != nullptr && p->count().here == 4, "Wiedererkennen am Namen");
            // Weder Inhalt noch Tags passen: Dateiname, dann Ordner darüber, sonst fragen
            {
                const auto entry = [] (const char* fileName, const char* folder, double seconds)
                {
                    PlaylistFile::Entry e;
                    e.stored.title = "unbekannt";
                    e.fileName = fileName;
                    e.folder = folder;
                    e.duration = seconds;
                    return e;
                };
                writeTone (laptop.getChildFile ("Musik/tief/vier.ogg"), 90.0, "Andere Tags", "Dora");
                const auto deep = lib.importNow (laptop.getChildFile ("Musik/tief/vier.ogg"));
                PlaylistFile l;
                l.name = "Namen";
                l.entries = { entry ("DREI.ogg", "egal", 15.0), entry ("Vier.ogg", "Tief", 15.0), entry ("Vier.ogg", "egal", 15.0), entry ("Drei.ogg", "Musik", 200.0), entry ("fehlt.ogg", "Musik", 15.0) };
                expect (l.write (changed));
                p = plan (changed, error);
                expect (p != nullptr && p->songs.size() == 5);
                if (p == nullptr || p->songs.size() != 5) return;
                expect (p->songs[0].id == three, "Dateiname");
                expect (p->songs[1].id == deep, "Ordner darueber");
                expect (p->songs[2].id == 0 && p->songs[2].choices.size() == 2, "mehrdeutig, muss fragen");
                expect (p->songs[3].id == 0 && p->songs[3].choices == std::vector { three }, "andere Laenge, muss fragen");
                expect (p->count().here == 2 && p->count().open == 2 && p->count().missing == 1);
            }
            // Pfade aus dem Ordner heraus und fremde Dateien
            for (auto* bad : { "..\\geheim.ogg", "C:\\Windows\\win.ini", "\\\\server\\x.ogg", "..\\Djing\\..\\..\\pc.db", "" })
                expect (PlaylistFile::resolve (file, bad) == juce::File(), bad);
            changed.replaceWithText ("#EXTM3U\r\nlied.mp3\r\n");
            expect (plan (changed, error) == nullptr && error.isNotEmpty());
            changed.replaceWithText ("#EXTM3U\r\n#DJING:{\"version\":1,\"name\":\"x\"}\r\n#DJING-TRACK:{\"hotCues\":3,\"key\":\"a\",\"videos\":[{\"cuts\":[1]}]}\r\n#DJING-TRACK:{kaputt\r\n");
            p = plan (changed, error);
            expect (p != nullptr && p->count().missing == 1, "beschaedigte Zeilen");
        }
    }

    void testTags (const juce::File& dir)
    {
        beginTest ("Tags in Dateien schreiben: Fremdes bleibt, Ton bleibt, Bibliothek und Deck ziehen nach");
        const auto bytes = [] (const juce::File& f) { juce::MemoryBlock m; f.loadFileAsData (m); return m; };
        const auto has = [&] (const juce::File& f, const char* text, size_t n) { const auto m = bytes (f); const auto* p = static_cast<const char*> (m.getData()); return std::search (p, p + m.getSize(), text, text + n) != p + m.getSize(); };
        Metadata wanted;
        wanted.title = juce::String::fromUTF8 ("Größer „Neu“ Ж");
        wanted.artist = juce::String::fromUTF8 ("Zoë & Ünal");
        wanted.album = "Platte";
        const auto same = [&] (const juce::File& f, const char* what)
        {
            const auto r = Metadata::write (f, wanted);
            const auto m = Metadata::read (f);
            expect (r.wasOk() && m.title == wanted.title && m.artist == wanted.artist && m.album == wanted.album && m.genre == wanted.genre, juce::String (what) + ": " + r.getErrorMessage() + " / " + m.artist + " - " + m.title);
            expect (Metadata::write (f, wanted).wasOk());
            expectEquals (f.getParentDirectory().getNumberOfChildFiles (juce::File::findFiles, "._djing*"), 0, "Kopie liegen geblieben");
        };

        // MP3 in allen drei Fassungen, mit fremden Feldern; 2.3 zusätzlich mit Füllbytes (unsynchronisation)
        juce::MemoryOutputStream audio;
        for (int i = 0; i < 100; ++i) { audio.write ("\xff\xfb\x90\x00", 4); audio.writeRepeatedByte (0, 413); }
        for (int version : { 2, 3, 4, 13 })
        {
            juce::MemoryOutputStream frames, mp3;
            const auto frame = [&] (const char* id, const char* data, int n)
            {
                frames.write (id, version == 2 ? 3 : 4);
                if (version == 2) { frames.writeByte (0); frames.writeByte ((char) (n >> 8)); frames.writeByte ((char) n); }
                else { if (version == 4) { frames.writeByte (0); frames.writeByte (0); frames.writeByte ((char) (n >> 7)); frames.writeByte ((char) (n & 127)); } else frames.writeIntBigEndian (n); frames.writeShort (0); }
                frames.write (data, (size_t) n);
            };
            juce::String big = juce::String::repeatedString ("Traktor", 40);
            frame (version == 2 ? "TT2" : "TIT2", "\0Alt", 4);
            frame (version == 2 ? "PRV" : "PRIV", big.toRawUTF8(), 280);
            frame (version == 2 ? "TXX" : "TXXX", "\0Feld\0Wert", 10);
            auto body = frames.getMemoryBlock();
            if (version == 13) { const char filled[] { 0x00, '\xff', 0x00, 0x00 }; juce::MemoryOutputStream more; more.write (body.getData(), body.getSize()); more.write ("PRIV", 4); more.writeIntBigEndian (2); more.writeShort (0); more.write (filled + 1, 3); body = more.getMemoryBlock(); }
            mp3.write ("ID3", 3);
            mp3.writeByte ((char) (version == 13 ? 3 : version)); mp3.writeByte (0); mp3.writeByte (version == 13 ? '\x80' : '\0');
            for (int shift = 21; shift >= 0; shift -= 7) mp3.writeByte ((char) ((body.getSize() >> shift) & 127));
            mp3.write (body.getData(), body.getSize());
            mp3.write (audio.getData(), audio.getDataSize());
            if (version == 3) { mp3.write ("TAG", 3); mp3.writeRepeatedByte ('x', 125); }
            const auto f = dir.getChildFile ("Tags/v" + juce::String (version) + ".mp3");
            f.getParentDirectory().createDirectory();
            f.replaceWithData (mp3.getData(), mp3.getDataSize());
            const auto created = f.getCreationTime();
            same (f, "MP3");
            expect (has (f, big.toRawUTF8(), 280) && has (f, "\0Feld\0Wert", 10), "fremde Felder verloren");
            expect (! has (f, "\0Alt", 4) && has (f, static_cast<const char*> (audio.getData()), audio.getDataSize()));
            expect (f.getCreationTime() == created, "Erstelldatum");
            if (version == 3) { const auto m = bytes (f); expect (std::memcmp (static_cast<const char*> (m.getData()) + m.getSize() - 125, "Gr\xf6\xdf" "er ?Neu?", 12) == 0, "Tag am Dateiende"); }
        }

        {
            // Nur alte Tags am Dateiende: Jahr, Titelnummer und Kommentar kommen mit nach vorne
            const auto f = dir.getChildFile ("Tags/alt.mp3");
            juce::MemoryOutputStream mp3;
            mp3.write (audio.getData(), audio.getDataSize());
            char old[128] { 'T', 'A', 'G', 'A', 'l', 't' };
            std::memcpy (old + 93, "1987Bemerkung", 13);
            old[126] = 7;
            old[127] = '\xff';
            mp3.write (old, 128);
            f.replaceWithData (mp3.getData(), mp3.getDataSize());
            same (f, "ID3v1");
            expect (has (f, "TRCK\0\0\0\x02\0\0\0" "7", 12) && has (f, "TYER\0\0\0\x05\0\0\0" "1987", 15) && has (f, "eng\0Bemerkung", 13), "alte Angaben verloren");
        }

        for (auto* path : { "Tags/x.wav", "Tags/x.ogg" })
        {
            const auto f = dir.getChildFile (path);
            writeTone (f, 120.0, {}, {});
            same (f, path);
            wanted.title = juce::String::repeatedString ("Lang ", 20000).trim();       // OGG: Kommentar über mehrere Seiten
            wanted.genre = "House";
            same (f, path);
            wanted.title = "Kurz";
            wanted.genre = {};
            same (f, path);
        }
        {
            const auto f = dir.getChildFile ("Tags/x.aiff");
            {
                juce::AiffAudioFormat aiff;
                std::unique_ptr<juce::OutputStream> stream = f.createOutputStream();
                auto writer = aiff.createWriterFor (stream, juce::AudioFormatWriterOptions{}.withSampleRate (44100.0).withNumChannels (2).withBitsPerSample (16));
                juce::AudioBuffer<float> b (2, 44101);
                b.clear();
                b.setSample (0, 100, 0.5f);
                writer->writeFromAudioSampleBuffer (b, 0, b.getNumSamples());
            }
            same (f, "AIFF");
        }

        // Beschädigt oder gesperrt: nichts ändert sich
        const auto broken = dir.getChildFile ("Tags/kaputt.mp3");
        juce::MemoryOutputStream bad;
        bad.write ("ID3\x03\0\0\0\0\x7f\x7f" "TIT2\0\0\0\x04\0\0\0Alt", 25);
        broken.replaceWithData (bad.getData(), bad.getDataSize());
        auto before = bytes (broken);
        expect (Metadata::write (broken, wanted).failed() && bytes (broken) == before, "beschaedigte Tags");
        const auto locked = dir.getChildFile ("Tags/x.wav");
        before = bytes (locked);
        wanted.title = "Gesperrt";
        {
            juce::FileInputStream open (locked);
            locked.setReadOnly (true);
            expect (Metadata::write (locked, wanted).failed() && bytes (locked) == before, "schreibgeschuetzt");
            locked.setReadOnly (false);
        }

        MusicLibrary lib (dir.getChildFile ("tags.db"));
        juce::String message;
        lib.onMessage = [&] (auto& m) { message = m; };
        const auto id = lib.importNow (locked);
        ControlRegistry registry;
        registerAllControls (registry);
        AudioEngine engine (registry);
        TrackLoader loader (engine, registry, &lib);
        lib.onTagsWritten = [&] (auto& t) { loader.rename (t.stored.id, t.stored.title, t.stored.artist); };
        loader.load (0, locked);
        expect (waitFor ([&] { return loader.getTrack (0) != nullptr && loader.getTrack (0)->isComplete() && ! loader.isLoading (0); }));
        loader.getTrack (0)->meta.hotCues[1] = 3.5;
        loader.getTrack (0)->meta.changed();
        // Zwei Änderungen direkt nacheinander heben sich nicht auf.
        tagfile::Changes first, second;
        first[tagfile::title] = "Vom Deck";
        second[tagfile::genre] = "Techno";
        lib.writeTags (id, first);
        lib.writeTags (id, second);
        expect (waitFor ([&] { return lib.find (id)->genre == "Techno"; }), "Zeitlimit");
        expect (lib.find (id)->stored.title == "Vom Deck" && loader.getTrack (0)->title == "Vom Deck" && Metadata::read (locked).title == "Vom Deck", message);
        expect (waitFor ([&] { return juce::exactlyEqual (lib.find (id)->stored.hotCues[1], 3.5); }), "Hot Cue bleibt");
        expect (lib.addFolder (locked.getParentDirectory()).wasOk());
        expect (waitFor ([&] { return ! lib.isChecking() && ! lib.isImporting() && lib.openAnalyses() == 0; }));
        expectEquals (lib.getLastCheck().changed, 0, "Abgleich haelt die Datei fuer fremd geaendert");
    }

    void runTest() override
    {
        using View = MusicLibrary::View;
        using Column = MusicLibrary::Column;
        const auto dir = juce::File::createTempFile (juce::String::fromUTF8 ("djing-bücherei"));
        const auto music = dir.getChildFile ("Musik"), db = dir.getChildFile ("library.db");
        writeTone (music.getChildFile ("a.ogg"), 128.0, juce::String::fromUTF8 ("Größter Hit"), "Zebra");
        writeTone (music.getChildFile ("Sub/Anna - Zweiter.wav"), 100.0, {}, {});
        writeTone (music.getChildFile ("Sub/Dritter.wav"), 140.0, {}, {});
        music.getChildFile ("notiz.txt").replaceWithText ("keine Musik");
        const auto original = juce::MemoryBlock ([&] { juce::MemoryBlock m; music.getChildFile ("a.ogg").loadFileAsData (m); return m; }());
        const auto originalTime = music.getChildFile ("a.ogg").getLastModificationTime();
        std::int64_t hit = 0, anna = 0, playlist = 0;

        beginTest ("OGG-Tags mit Umlauten ohne Hilfe von Windows");
        {
            juce::String error;
            const auto decoder = AudioDecoder::open (music.getChildFile ("a.ogg"), error);
            expect (decoder != nullptr && decoder->tag ("title") == juce::String::fromUTF8 ("Größter Hit"), decoder != nullptr ? decoder->tag ("title") : error);
        }

        beginTest ("Import, Tags, Analyse");
        {
            MusicLibrary lib (db);
            juce::String message;
            lib.onMessage = [&] (auto& m) { message = m; };
            lib.import ({ music });
            expect (waitFor ([&] { return lib.size() == 3 && ! lib.isImporting() && lib.openAnalyses() == 0; }), "Zeitlimit");
            waitFor ([] { return false; }, 100);
            const auto ids = lib.query (View::all, 0, {}, Column::title, true);
            expectEquals ((int) ids.size(), 3);
            for (auto id : ids)
            {
                auto* t = lib.find (id);
                logMessage ("  " + t->stored.artist + " | " + t->stored.title + " | " + juce::String (t->stored.bpm, 2) + " | " + keyText (t->stored.key) + " | " + juce::String (t->duration, 2) + " s");
                if (t->stored.title == juce::String::fromUTF8 ("Größter Hit")) hit = id;
                if (t->stored.artist == "Anna") anna = id;
            }
            expect (hit != 0 && anna != 0, "OGG-Tags und Name aus Datei");
            if (hit == 0 || anna == 0) return;
            expectWithinAbsoluteError (lib.find (hit)->stored.bpm, 128.0, 0.05);
            expectWithinAbsoluteError (lib.find (anna)->stored.bpm, 100.0, 0.05);
            expectEquals (lib.find (anna)->stored.title, juce::String ("Zweiter"));
            expectWithinAbsoluteError (lib.find (hit)->duration, 15.0, 0.1);

            beginTest ("Suche, Sortierung, Favoriten, Notizen, Playlists, Historie");
            expectEquals ((int) lib.query (View::all, 0, juce::String::fromUTF8 ("größter zebra"), Column::title, true).size(), 1);
            expectEquals ((int) lib.query (View::all, 0, "gibtsnicht", Column::title, true).size(), 0);
            expect (lib.query (View::all, 0, {}, Column::bpm, true).front() == anna);
            expect (lib.query (View::all, 0, {}, Column::bpm, false).back() == anna);
            lib.setFavorite (hit, true);
            lib.setNotes (anna, "Guter Einstieg; DROP TABLE tracks; '\"", "warmup, house");
            expect (lib.query (View::favorites, 0, {}, Column::title, true) == std::vector<std::int64_t> { hit });
            expectEquals ((int) lib.query (View::all, 0, "warmup", Column::title, true).size(), 1);
            playlist = lib.createPlaylist ("Samstag");
            lib.addToPlaylist (playlist, { anna, hit, anna });
            expect (lib.query (View::playlist, playlist, {}, (Column) 0, true) == std::vector<std::int64_t> { anna, hit });

            beginTest ("Cues und Grid werden ueber den Loader gespeichert");
            ControlRegistry registry;
            registerAllControls (registry);
            AudioEngine engine (registry);
            TrackLoader loader (engine, registry, &lib);
            loader.load (0, lib.find (hit)->file());
            expect (waitFor ([&] { return loader.getTrack (0) != nullptr && loader.getTrack (0)->isComplete(); }));
            auto track = loader.getTrack (0);
            expectEquals (track->title, juce::String::fromUTF8 ("Größter Hit"));
            expectWithinAbsoluteError (track->meta.bpm.load(), 128.0, 0.05);
            track->meta.hotCues[2] = 7.123456789;
            track->meta.cue = 1.5;
            track->meta.bpm = 127.9;
            track->meta.changed();
            expect (waitFor ([&] { return std::abs (lib.find (hit)->stored.bpm - 127.9) < 1.0e-9; }));
            track->meta.hotCues[5] = 9.0;
            track->meta.changed();
            loader.load (0, lib.find (anna)->file());        // ohne Pause fuer den Timer
            expectWithinAbsoluteError (lib.find (hit)->stored.hotCues[5], 9.0, 1.0e-9, "Aenderung kurz vor dem Laden verloren");
            expect (waitFor ([&] { return loader.getTrack (0) != track && ! loader.isLoading (0); }));
            loader.assign (0, track);
            const auto other = std::make_shared<Track> (lib.find (anna)->file(), 48000.0, 480);
            other->libraryId = anna;
            const auto now = juce::Time::currentTimeMillis();
            const std::int64_t day = 24 * 3600 * 1000;
            lib.played (*track, 0, now - 5000);
            lib.played (*track, 1, now - 4000);             // derselbe Track auf dem zweiten Deck
            lib.played (*other, 1, now);
            expectEquals (lib.find (hit)->playCount, 1);

            beginTest ("Historie je Abend, Export, Reihenfolge der Playlist");
            expectEquals ((int) lib.getSessions().size(), 1);
            const auto session = lib.getSessions().front();
            expectEquals (session.tracks, 2);
            expect (lib.query (View::history, session.id, {}, (Column) 0, true) == std::vector<std::int64_t> { hit, anna }, "Reihenfolge wie gespielt");
            expect (lib.query (View::history, session.id, {}, Column::lastPlayed, false) == std::vector<std::int64_t> { anna, hit });
            expect (lib.getPlayTimes (session.id)[hit] == now - 5000 && lib.playedTonight (hit) == now - 5000);
            const auto text = lib.toText ({ anna, hit });
            expect (text.startsWith ("Anna - Zweiter\r\n") && text.endsWith (juce::String::fromUTF8 (" - Größter Hit\r\n")), text);
            const auto order = [&] { return lib.query (View::playlist, playlist, {}, (Column) 0, true); };
            lib.moveInPlaylist (playlist, { hit }, 0);
            expect (order() == std::vector<std::int64_t> { hit, anna });
            lib.moveInPlaylist (playlist, { hit }, 2);
            expect (order() == std::vector<std::int64_t> { anna, hit });
            lib.moveInPlaylist (playlist, { hit }, 1);
            expect (order() == std::vector<std::int64_t> { anna, hit }, "auf den eigenen Platz");
            lib.removeFromSession (session.id, { anna });
            expect (lib.query (View::history, session.id, {}, (Column) 0, true) == std::vector<std::int64_t> { hit });
            expect (lib.playedTonight (anna) == 0 && lib.playedTonight (hit) > 0);
            expect (lib.find (anna)->playCount == 0 && lib.find (anna)->lastPlayed == 0, "Zaehler nach dem Entfernen");
            {
                // Zwei Abende von frueher: einer bleibt, einer ist zu alt.
                DatabaseManager d (db);
                for (auto age : { 10 * day, (MusicLibrary::historyDays + 1) * day })
                {
                    DatabaseManager::Statement (d, "INSERT INTO sessions (started_at) VALUES (?)").bind (now - age).run();
                    const auto id = d.lastInsertId();
                    DatabaseManager::Statement (d, "INSERT INTO history (track_id, deck, played_at, session_id) VALUES (?, 0, ?, ?)").bind (hit).bind (now - age).bind (id).run();
                }
            }
            loader.load (1, lib.find (hit)->file());
            expect (loader.getTrack (1) == track, "Gleiche Datei auf zwei Decks teilt sich den Track");
        }

        beginTest ("Alles ist nach Neustart noch da");
        {
            MusicLibrary lib (db);
            expect (lib.getWarning().isEmpty());
            auto* t = lib.find (hit);
            expect (t != nullptr && t->favorite);
            if (t == nullptr) return;
            expectWithinAbsoluteError (t->stored.hotCues[2], 7.123456789, 1.0e-9);
            expectEquals (t->stored.hotCues[0], -1.0);
            expectEquals (t->stored.cue, 1.5);
            expectEquals (lib.find (anna)->comment, juce::String ("Guter Einstieg; DROP TABLE tracks; '\""));
            expect (lib.query (View::history, 0, {}, (Column) 0, true) == std::vector<std::int64_t> { hit });
            expectEquals ((int) lib.getSessions().size(), 2, "alter Abend geloescht");
            {
                Track again (t->file(), 48000.0, 480);
                again.libraryId = hit;
                lib.played (again, 0, juce::Time::currentTimeMillis());
                expectEquals ((int) lib.getSessions().size(), 3, "neuer Start = neuer Abend");
                lib.deleteSession (lib.getSessions().front().id);
                lib.continueSession();                      // nach einem Absturz geht der Abend weiter
                again.libraryId = anna;
                lib.played (again, 0, juce::Time::currentTimeMillis());
                expect (lib.getSessions().size() == 2 && lib.getSessions().front().tracks == 2);
                lib.removeFromSession (lib.getSessions().front().id, { anna });
            }
            expectEquals (lib.getPlaylists().front().name, juce::String ("Samstag"));

            beginTest ("Verschobene Dateien werden erkannt, Cues bleiben erhalten");
            const auto moved = dir.getChildFile ("Neu/umbenannt.ogg");
            moved.getParentDirectory().createDirectory();
            expect (music.getChildFile ("a.ogg").moveFileTo (moved));
            lib.startBackgroundWork();
            expect (waitFor ([&] { return lib.find (hit)->missing; }), "als fehlend erkannt");
            expectEquals ((int) lib.query (View::missing, 0, {}, Column::title, true).size(), 1);
            expect (waitFor ([&] { return dir.getChildFile ("library.db.bak").existsAsFile(); }), "Sicherung angelegt");
            lib.searchMissingIn (dir);
            expect (waitFor ([&] { return ! lib.find (hit)->missing; }));
            expectEquals (lib.find (hit)->path, moved.getFullPathName());
            expectWithinAbsoluteError (lib.find (hit)->stored.hotCues[2], 7.123456789, 1.0e-9);

            juce::MemoryBlock now;
            moved.loadFileAsData (now);
            expect (now == original && moved.getLastModificationTime() == originalTime, "Originaldatei unveraendert");

            lib.remove ({ anna });
            expect (lib.size() == 2 && music.getChildFile ("Sub/Anna - Zweiter.wav").existsAsFile(), "Entfernen loescht keine Datei");
            expectEquals ((int) lib.query (View::playlist, playlist, {}, (Column) 0, true).size(), 1);
        }

        beginTest ("MP3-Tags und eingebettetes Cover");
        {
            juce::Image image (juce::Image::RGB, 40, 40, true);
            image.clear (image.getBounds(), juce::Colours::red);
            juce::MemoryOutputStream png, frames, mp3;
            juce::PNGImageFormat().writeImageToStream (image, png);
            const auto frame = [&frames] (const char* id, const void* data, size_t size)
            {
                frames.write (id, 4);
                frames.writeIntBigEndian ((int) size);
                frames.writeShort (0);
                frames.write (data, size);
            };
            frame ("TIT2", "\0Nachtfahrt", 11);
            frame ("TPE1", "\0Testband", 9);
            juce::MemoryOutputStream picture;
            picture.write ("\0image/png\0\x03\0", 13);
            picture.write (png.getData(), png.getDataSize());
            frame ("APIC", picture.getData(), picture.getDataSize());
            const auto size = (int) frames.getDataSize();
            mp3.write ("ID3\x03\0\0", 6);
            for (int shift = 21; shift >= 0; shift -= 7)
                mp3.writeByte ((char) ((size >> shift) & 127));
            mp3.write (frames.getData(), frames.getDataSize());
            for (int i = 0; i < 200; ++i)       // stille Frames, 128 kbit/s, 44,1 kHz
            {
                mp3.write ("\xff\xfb\x90\x00", 4);
                mp3.writeRepeatedByte (0, 413);
            }
            const auto f = dir.getChildFile ("cover.mp3");
            f.replaceWithData (mp3.getData(), mp3.getDataSize());
            const auto m = Metadata::read (f);
            expectEquals (m.title, juce::String ("Nachtfahrt"));
            expectEquals (m.artist, juce::String ("Testband"));
            expectWithinAbsoluteError (m.duration, 5.22, 0.2);
            const auto cover = Metadata::readCover (f);
            expect (cover.isValid() && cover.getWidth() == cover.getHeight(), "Cover fehlt");
            if (cover.isValid())
                expect (cover.getPixelAt (cover.getWidth() / 2, cover.getHeight() / 2).getRed() > 200, "Cover falsch");
        }

        testTags (dir);
        testTransfer (dir.getChildFile ("mitnehmen"));

        beginTest ("Beschaedigte Datenbank: Sicherung wird benutzt");
        {
            for (auto* e : { "-wal", "-shm" }) dir.getChildFile (juce::String ("library.db") + e).deleteFile();
            db.replaceWithText ("das ist keine Datenbank, sondern Text mit genug Zeichen fuer einen Kopf ........................................................");
            MusicLibrary lib (db);
            expect (lib.getWarning().isNotEmpty());
            expect (lib.find (hit) != nullptr, "Track aus Sicherung");
            expectEquals (dir.findChildFiles (juce::File::findFiles, false, "library.db.defekt-*").size(), 1);
        }

        beginTest ("Musikordner: neu, geaendert, verschoben, geloescht, Laufwerk weg");
        {
            const auto root = dir.getChildFile ("Sammlung"), db2 = dir.getChildFile ("ordner.db");
            writeTone (root.getChildFile ("Eins.wav"), 120.0, {}, {});
            writeTone (root.getChildFile ("House/Zwei.wav"), 124.0, {}, {});
            writeTone (root.getChildFile ("House/Drei.wav"), 130.0, {}, {});
            root.getChildFile ("House/._Drei.wav").replaceWithText ("macOS-Rest");
            MusicLibrary lib (db2);
            juce::StringArray messages;
            lib.onMessage = [&] (auto& m) { messages.add (m); };
            const auto idle = [&] { return waitFor ([&] { return ! lib.isChecking() && ! lib.isImporting() && lib.openAnalyses() == 0; }) && (waitFor ([] { return false; }, 60), true); };
            const auto byTitle = [&] (const char* t) -> const LibraryTrack* { for (auto id : lib.query (View::all, 0, {}, Column::title, true)) if (lib.find (id)->stored.title == t) return lib.find (id); return nullptr; };
            const auto recheck = [&] { lib.checkFolders(); expect (idle(), "Zeitlimit"); return lib.getLastCheck(); };

            expect (lib.addFolder (root.getChildFile ("House")).wasOk());
            expect (idle());
            expectEquals (lib.size(), 2);
            expect (lib.addFolder (root).wasOk(), "uebergeordneter Ordner nimmt den alten auf");
            expect (idle());
            expect (lib.getFolders().size() == 1 && lib.getFolders()[0].tracks == 3 && lib.size() == 3);
            expect (lib.addFolder (root.getChildFile ("House")).failed(), "schon enthalten");

            auto r = recheck();
            expect (r.files == 3 && r.added + r.changed + r.moved + r.missing + r.restored + r.failed == 0, r.text());

            const auto zwei = byTitle ("Zwei")->stored.id;
            lib.setNotes (zwei, "Notiz", "peak");
            lib.setFavorite (zwei, true);
            const double bpm = lib.find (zwei)->stored.bpm;
            expectWithinAbsoluteError (bpm, 124.0, 0.05);
            root.getChildFile ("House/Zwei.wav").setLastModificationTime (juce::Time::getCurrentTime() + juce::RelativeTime::minutes (5.0));
            root.getChildFile ("Techno").createDirectory();
            root.getChildFile ("House/Drei.wav").moveFileTo (root.getChildFile ("Techno/Drei neu.wav"));
            const auto drei = byTitle ("Drei")->stored.id;
            root.getChildFile ("Eins.wav").deleteFile();
            writeTone (root.getChildFile ("Techno/Vier.wav"), 140.0, {}, {});
            r = recheck();
            expect (r.added == 1 && r.changed == 1 && r.moved == 1 && r.missing == 1 && r.restored == 0, r.text());
            expect (lib.find (zwei)->comment == "Notiz" && lib.find (zwei)->favorite && juce::exactlyEqual (lib.find (zwei)->stored.bpm, bpm), "Notizen und Grid bleiben");
            expect (lib.find (drei)->path.endsWith ("Drei neu.wav") && ! lib.find (drei)->missing && lib.size() == 4);
            expect (byTitle ("Eins")->missing);

            lib.remove ({ byTitle ("Vier")->stored.id });
            r = recheck();
            expect (r.added == 0 && byTitle ("Vier") == nullptr, "Entfernte Tracks kommen nicht zurueck");
            lib.import ({ root.getChildFile ("Techno/Vier.wav") });
            expect (idle() && byTitle ("Vier") != nullptr, "ausser man importiert sie ausdruecklich");

            const auto away = dir.getChildFile ("abgezogen");
            expect (root.moveFileTo (away));
            r = recheck();
            expect (! lib.getFolders()[0].available && r.missing == 3 && lib.size() == 4, r.text());
            expect (away.moveFileTo (root));
            r = recheck();
            expect (lib.getFolders()[0].available && r.restored == 3 && r.changed == 0, r.text());
            lib.removeFolder (lib.getFolders()[0].id);
            expect (lib.getFolders().empty() && lib.size() == 4);
        }

        beginTest ("Abgleich vieler Dateien ist schnell");
        {
            const auto root = dir.getChildFile ("viele"), db3 = dir.getChildFile ("viele.db");
            for (int f = 0; f < 100; ++f)
            {
                const auto folder = root.getChildFile ("Album " + juce::String (f));
                folder.createDirectory();
                for (int i = 0; i < 50; ++i) folder.getChildFile ("Titel " + juce::String (i) + ".mp3").create();
            }
            std::vector<FileEntry> entries;
            expect (scanFolder (root.getFullPathName(), std::atomic<bool> { false }, entries));
            expectEquals ((int) entries.size(), 5000);
            {
                DatabaseManager d (db3);
                DatabaseManager::Transaction t (d);
                DatabaseManager::Statement s (d, "INSERT INTO tracks (path, title, analyzed, file_size, file_time) VALUES (?,?,1,?,?)");
                for (auto& e : entries) s.bind (e.path).bind (juce::File (e.path).getFileNameWithoutExtension()).bind (e.size).bind (e.time).run();
                DatabaseManager::Statement (d, "INSERT INTO folders (path) VALUES (?)").bind (root.getFullPathName()).run();
            }
            MusicLibrary lib (db3);
            lib.startBackgroundWork();
            expect (waitFor ([&] { return ! lib.isChecking() && lib.getLastCheck().seconds >= 0.0; }));
            const auto r = lib.getLastCheck();
            logMessage ("  5000 Dateien in 100 Ordnern: " + juce::String (r.seconds * 1000.0, 0) + " ms, " + r.text());
            expect (r.files == 5000 && r.added + r.changed + r.missing == 0 && r.seconds < 2.0);
        }

        beginTest ("Grosse Bibliothek bleibt schnell");
        {
            const auto big = dir.getChildFile ("gross.db");
            {
                DatabaseManager d (big);
                DatabaseManager::Transaction t (d);
                DatabaseManager::Statement s (d, "INSERT INTO tracks (path, title, artist, bpm, analyzed) VALUES (?,?,?,?,1)");
                for (int i = 0; i < 30000; ++i)
                    s.bind ("Z:\\x\\" + juce::String (i) + ".mp3").bind ("Titel " + juce::String (i * 7919 % 30000)).bind ("Interpret " + juce::String (i % 500)).bind (100.0 + i % 60).run();
            }
            const auto t0 = juce::Time::getMillisecondCounterHiRes();
            MusicLibrary lib (big);
            const auto t1 = juce::Time::getMillisecondCounterHiRes();
            const auto found = lib.query (View::all, 0, "interpret 42", Column::title, true);
            const auto t2 = juce::Time::getMillisecondCounterHiRes();
            logMessage ("  30000 Tracks: Laden " + juce::String (t1 - t0, 0) + " ms, Suche und Sortierung " + juce::String (t2 - t1, 0) + " ms, Treffer " + juce::String ((int) found.size()));
            expect (lib.size() == 30000 && ! found.empty());
        }
        dir.deleteRecursively();
    }
};

static LibraryTests libraryTests;

/** Misst Einlesen und Abgleich eines echten Ordners mit einer temporären Datenbank. Dateien werden nur gelesen. */
int runLibraryTool (const juce::String& path)
{
    const auto dir = juce::File::createTempFile ("djing-lib");
    {
        std::vector<FileEntry> entries;
        const auto now = [] { return juce::Time::getMillisecondCounterHiRes(); };
        auto t0 = now();
        const bool ok = scanFolder (path, std::atomic<bool> { false }, entries);
        std::cout << "Verzeichnis: " << (ok ? "" : "FEHLER ") << entries.size() << " Dateien, " << now() - t0 << " ms" << std::endl;
        const auto wait = [] (MusicLibrary& l) { while (l.isChecking() || l.isImporting()) juce::MessageManager::getInstance()->runDispatchLoopUntil (20); juce::MessageManager::getInstance()->runDispatchLoopUntil (50); };
        const auto report = [&] (MusicLibrary& l) { std::cout << "  Pruefzeit " << l.getLastCheck().seconds * 1000.0 << " ms, gesamt " << now() - t0 << " ms: " << l.getLastCheck().text() << std::endl; };
        {
            MusicLibrary l (dir.getChildFile ("library.db"));
            t0 = now();
            l.addFolder (juce::File (path));
            wait (l);
            std::cout << "Erstes Einlesen" << std::endl;
            report (l);
            const int open = l.openAnalyses();
            const auto a0 = now();
            juce::MessageManager::getInstance()->runDispatchLoopUntil (20000);
            if (const int done = open - l.openAnalyses(); done > 0) std::cout << "Analyse: " << (now() - a0) / done << " ms je Track, offen " << l.openAnalyses() << std::endl;
        }
        t0 = now();
        MusicLibrary l (dir.getChildFile ("library.db"));
        std::cout << "Neustart: Bibliothek geladen nach " << now() - t0 << " ms" << std::endl;
        t0 = now();
        l.startBackgroundWork();
        wait (l);
        report (l);
    }
    dir.deleteRecursively();
    return 0;
}
