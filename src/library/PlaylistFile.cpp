#include "PlaylistFile.h"
#include "core/Text.h"

namespace dj
{
static const char* const headerMark = "#DJING:";
static const char* const trackMark = "#DJING-TRACK:";

static juce::String oneLine (const juce::String& s) { return s.replaceCharacters ("\r\n", "  "); }
static juce::String toJson (const juce::var& v) { return juce::JSON::toString (v, juce::JSON::FormatOptions().withSpacing (juce::JSON::Spacing::none).withMaxDecimalPlaces (12)); }

bool PlaylistFile::write (const juce::File& target) const
{
    juce::String text ("#EXTM3U\r\n");
    auto header = std::make_unique<juce::DynamicObject>();
    header->setProperty ("version", 1);
    header->setProperty ("name", name);
    text << headerMark << toJson (header.release()) << "\r\n";
    for (auto& e : entries)
    {
        auto o = std::make_unique<juce::DynamicObject>();
        o->setProperty ("print", e.print);
        o->setProperty ("file", e.fileName);
        o->setProperty ("folder", e.folder);
        o->setProperty ("title", e.stored.title);
        o->setProperty ("artist", e.stored.artist);
        o->setProperty ("duration", e.duration);
        o->setProperty ("bpm", e.stored.bpm);
        o->setProperty ("firstBeat", e.stored.firstBeat);
        o->setProperty ("key", e.stored.key);
        o->setProperty ("cue", e.stored.cue);
        juce::Array<juce::var> cues, videos;
        for (auto c : e.stored.hotCues) cues.add (c);
        o->setProperty ("hotCues", cues);
        o->setProperty ("comment", e.comment);
        o->setProperty ("tags", e.tags);
        o->setProperty ("analyzed", e.analyzed);
        for (auto& v : e.videos)
        {
            auto x = std::make_unique<juce::DynamicObject>();
            x->setProperty ("path", v.path);
            x->setProperty ("offset", v.settings.offset);
            x->setProperty ("start", v.settings.start);
            x->setProperty ("end", v.settings.end);
            x->setProperty ("loop", v.settings.loop);
            x->setProperty ("speed", v.settings.speed);
            x->setProperty ("manual", v.settings.fit == SongVideo::Fit::manual);
            juce::Array<juce::var> cuts;
            for (auto& c : v.settings.cuts) cuts.add (juce::Array<juce::var> { c.song, c.video });
            x->setProperty ("cuts", cuts);
            videos.add (x.release());
        }
        if (! videos.isEmpty()) o->setProperty ("videos", videos);
        text << "#EXTINF:" << juce::roundToInt (e.duration) << "," << oneLine (e.stored.artist.isNotEmpty() ? e.stored.artist + " - " + e.stored.title : e.stored.title) << "\r\n"
             << trackMark << toJson (o.release()) << "\r\n";
        if (e.path.isNotEmpty()) text << e.path << "\r\n";
    }
    return target.replaceWithData (text.toRawUTF8(), text.getNumBytesAsUTF8());
}

juce::Result PlaylistFile::read (const juce::File& source, PlaylistFile& list)
{
    juce::MemoryBlock data;
    if (source.getSize() > 50 * 1024 * 1024 || ! source.loadFileAsData (data))
        return juce::Result::fail (T8 ("Datei nicht lesbar: ") + source.getFullPathName());
    const auto number = [] (const juce::var& v, double low, double high, double otherwise) { const double d = v.isVoid() ? otherwise : (double) v; return d >= low && d <= high ? d : otherwise; };
    const double day = 24 * 3600.0;
    bool ours = false;
    list = {};
    for (const auto& line : juce::StringArray::fromLines (data.toString()))
    {
        if (line.startsWith (headerMark))
        {
            const auto o = juce::JSON::parse (line.substring ((int) std::strlen (headerMark)));
            if ((int) o["version"] > 1)
                return juce::Result::fail (T8 ("Diese Playlist stammt aus einer neueren Version von Djing."));
            list.name = o["name"].toString().trim();
            ours = o.isObject();
        }
        else if (line.startsWith (trackMark))
        {
            const auto o = juce::JSON::parse (line.substring ((int) std::strlen (trackMark)));
            if (! o.isObject()) continue;
            Entry e;
            e.print = o["print"].toString();
            e.fileName = o["file"].toString();
            e.folder = o["folder"].toString();
            e.stored.title = o["title"].toString();
            e.stored.artist = o["artist"].toString();
            e.comment = o["comment"].toString();
            e.tags = o["tags"].toString();
            e.duration = number (o["duration"], 0.0, day, 0.0);
            e.stored.bpm = number (o["bpm"], 20.0, 999.0, 0.0);
            e.stored.firstBeat = number (o["firstBeat"], -day, day, 0.0);
            e.stored.key = (int) number (o["key"], 0.0, 23.0, -1.0);
            e.stored.cue = number (o["cue"], 0.0, day, 0.0);
            if (const auto* cues = o["hotCues"].getArray())
                for (size_t i = 0; i < e.stored.hotCues.size(); ++i)
                    e.stored.hotCues[i] = number ((*cues)[(int) i], 0.0, day, -1.0);
            e.analyzed = (bool) o["analyzed"];
            if (const auto* videos = o["videos"].getArray())
                for (auto& x : *videos)
                {
                    Video v { x["path"].toString(), {} };
                    v.settings.offset = number (x["offset"], -day, day, 0.0);
                    v.settings.start = number (x["start"], 0.0, day, 0.0);
                    v.settings.end = number (x["end"], 0.0, day, 0.0);
                    v.settings.loop = (bool) x["loop"];
                    v.settings.speed = number (x["speed"], 0.5, 2.0, 1.0);
                    v.settings.fit = (bool) x["manual"] ? SongVideo::Fit::manual : SongVideo::Fit::open;
                    if (const auto* cuts = x["cuts"].getArray())
                        for (auto& c : *cuts)
                            if (c.isArray() && c.size() == 2) v.settings.cuts.push_back ({ number (c[0], -day, day, 0.0), number (c[1], -day, day, 0.0) });
                    e.videos.push_back (std::move (v));
                }
            list.entries.push_back (std::move (e));
        }
        else if (line.trim().isNotEmpty() && ! line.startsWithChar ('#') && ! list.entries.empty())
            list.entries.back().path = line.trim();
    }
    if (! ours)
        return juce::Result::fail (T8 ("Das ist keine von Djing exportierte Playlist: ") + source.getFileName());
    if (list.name.isEmpty()) list.name = source.getFileNameWithoutExtension();
    return juce::Result::ok();
}

juce::File PlaylistFile::resolve (const juce::File& list, const juce::String& path)
{
    if (path.isEmpty() || juce::File::isAbsolutePath (path) || path.containsChar (':'))
        return {};
    const auto folder = list.getParentDirectory();
    const auto f = folder.getChildFile (path);
    return f.isAChildOf (folder) && f.existsAsFile() ? f : juce::File();
}

/** In Stücken, damit das Beenden von Djing nicht auf ein großes Video wartet. Unter dem echten Namen erscheint nur eine vollständige Datei. */
static juce::String copyFile (const juce::File& from, const juce::File& to, const std::atomic<bool>& stop)
{
    const auto part = to.getSiblingFile (to.getFileName() + ".djing-teil");
    const juce::ScopeGuard cleanUp { [&part] { part.deleteFile(); } };
    part.deleteFile();
    {
        juce::FileInputStream in (from);
        juce::FileOutputStream out (part);
        if (! in.openedOk())  return T8 ("nicht lesbar");
        if (! out.openedOk()) return T8 ("Ziel nicht beschreibbar");
        juce::HeapBlock<char> buffer (1 << 20);
        for (;;)
        {
            if (stop) return "abgebrochen";
            const int n = in.read (buffer, 1 << 20);
            if (n < 0 || in.getStatus().failed()) return T8 ("nicht lesbar");
            if (n == 0) break;
            if (! out.write (buffer, (size_t) n)) return T8 ("Schreiben fehlgeschlagen");
        }
        out.flush();
        if (out.getStatus().failed()) return T8 ("Schreiben fehlgeschlagen");
    }
    if (part.getSize() != from.getSize()) return T8 ("unvollständig kopiert");
    part.setLastModificationTime (from.getLastModificationTime());
    return part.moveFileTo (to) ? juce::String() : T8 ("Ziel nicht beschreibbar");
}

FileCopy FileCopy::into (const juce::File& folder, const juce::File& source, bool refresh, const std::function<juce::String (const juce::File&)>& fingerprint, const std::atomic<bool>& stop)
{
    FileCopy result;
    const auto fail = [&] (const juce::String& why) { result.error = source.getFileName() + ": " + why; return result; };
    if (! folder.createDirectory())
        return fail (T8 ("Ordner nicht beschreibbar: ") + folder.getFullPathName());
    const auto print = fingerprint (source);
    if (print.isEmpty())
        return fail (T8 ("nicht lesbar"));
    auto target = folder.getChildFile (source.getFileName());
    for (int n = 2; target.exists(); ++n)
    {
        if (target == source || (target.existsAsFile() && fingerprint (target) == print))
        {
            // FAT speichert Zeiten nur auf zwei Sekunden genau.
            if (target == source || ! refresh || std::abs ((target.getLastModificationTime() - source.getLastModificationTime()).inSeconds()) < 3.0)
            {
                result.file = target;
                return result;
            }
            break;
        }
        target = folder.getChildFile (source.getFileNameWithoutExtension() + " (" + juce::String (n) + ")" + source.getFileExtension());
    }
    if (const auto space = folder.getBytesFreeOnVolume(); space > 0 && space < source.getSize() + (1 << 20))
    {
        result.full = true;
        return fail ("zu wenig Platz auf " + folder.getFullPathName().substring (0, 2));
    }
    if (const auto why = copyFile (source, target, stop); why.isNotEmpty())
        return fail (why);
    result.file = target;
    result.copied = true;
    return result;
}
}
