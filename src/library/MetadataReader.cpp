#include "MetadataReader.h"
#include "audio/AudioDecoder.h"
#include "core/Text.h"
#include "TagWriter.h"
#include <windows.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <wrl/client.h>

namespace dj
{
using Microsoft::WRL::ComPtr;

static ComPtr<IPropertyStore> openStore (const juce::File& file)
{
    ComPtr<IPropertyStore> store;
    SHGetPropertyStoreFromParsingName (file.getFullPathName().toWideCharPointer(), nullptr, GPS_DEFAULT, IID_PPV_ARGS (&store));
    return store;
}

static juce::String getText (IPropertyStore& store, const PROPERTYKEY& key)
{
    PROPVARIANT v;
    PropVariantInit (&v);
    juce::String text;
    if (SUCCEEDED (store.GetValue (key, &v)))
    {
        if (v.vt == (VT_VECTOR | VT_LPWSTR))
        {
            juce::StringArray parts;
            for (ULONG i = 0; i < v.calpwstr.cElems; ++i)
                parts.add (juce::String (v.calpwstr.pElems[i]));
            text = parts.joinIntoString (", ");
        }
        else if (PWSTR s = nullptr; v.vt != VT_EMPTY && SUCCEEDED (PropVariantToStringAlloc (v, &s)))
        {
            text = juce::String (s);
            CoTaskMemFree (s);
        }
    }
    PropVariantClear (&v);
    return text.trim();
}

/** Nur was wirklich in der Datei steht, ohne Ersatz aus dem Dateinamen. */
static Metadata readTags (const juce::File& file)
{
    Metadata m;
    if (auto store = openStore (file))
    {
        m.title = getText (*store.Get(), PKEY_Title);
        m.artist = getText (*store.Get(), PKEY_Music_Artist);
        m.album = getText (*store.Get(), PKEY_Music_AlbumTitle);
        m.genre = getText (*store.Get(), PKEY_Music_Genre);
        PROPVARIANT v;
        PropVariantInit (&v);
        ULONGLONG ticks = 0;
        if (SUCCEEDED (store->GetValue (PKEY_Media_Duration, &v)) && SUCCEEDED (PropVariantToUInt64 (v, &ticks)))
            m.duration = (double) ticks * 1.0e-7;
        PropVariantClear (&v);
    }
    const auto fill = [&m] (const juce::String& title, const juce::String& artist, const juce::String& album, const juce::String& genre)
    {
        if (m.title.isEmpty())  m.title = title;
        if (m.artist.isEmpty()) m.artist = artist;
        if (m.album.isEmpty())  m.album = album;
        if (m.genre.isEmpty())  m.genre = genre;
    };
    if (file.hasFileExtension ("wav;aif;aiff;aifc"))
    {
        const auto v = tagfile::read (file);
        fill (v[tagfile::title], v[tagfile::artist], v[tagfile::album], v[tagfile::genre]);
    }

    // Formate ohne Windows-Unterstützung (AIFF, teils OGG): eingebettete Kommentare und Länge aus dem Dekoder.
    if (m.duration <= 0.0 || (m.title.isEmpty() && file.hasFileExtension ("ogg;flac")))
    {
        juce::String error;
        if (const auto decoder = AudioDecoder::open (file, error))
        {
            m.duration = (double) decoder->estimatedFrames() / decoder->sampleRate();
            fill (decoder->tag ("title"), decoder->tag ("artist"), decoder->tag ("album"), decoder->tag ("genre"));
        }
    }
    return m;
}

Metadata Metadata::read (const juce::File& file)
{
    auto m = readTags (file);

    // Ohne Tags: üblicher Dateiname "Interpret - Titel"
    if (m.title.isEmpty())
    {
        const auto name = file.getFileNameWithoutExtension();
        if (name.contains (" - ") && m.artist.isEmpty())
        {
            m.artist = name.upToFirstOccurrenceOf (" - ", false, false).trim();
            m.title = name.fromFirstOccurrenceOf (" - ", false, false).trim();
        }
        else
        {
            m.title = name;
        }
    }
    return m;
}

/** Liefert leeren Text, wenn beide Dateien denselben Ton enthalten. */
static juce::String compareSound (const juce::File& a, const juce::File& b)
{
    juce::String error;
    const auto x = AudioDecoder::open (a, error), y = AudioDecoder::open (b, error);
    if (x == nullptr || y == nullptr)
        return error;
    if (! juce::exactlyEqual (x->sampleRate(), y->sampleRate()))
        return "andere Abtastrate";
    constexpr int block = 16384;
    std::vector<float> buffers[4];
    for (auto& f : buffers) f.resize ((size_t) block);
    const auto fill = [&] (AudioDecoder& d, int first)
    {
        int n = 0;
        for (int got = 1; n < block && got > 0; n += juce::jmax (0, got))
            got = d.read (buffers[first].data() + n, buffers[first + 1].data() + n, block - n);
        return n;
    };
    for (;;)
    {
        const int n = fill (*x, 0), m = fill (*y, 2);
        const auto bytes = (size_t) n * sizeof (float);
        if (n != m || std::memcmp (buffers[0].data(), buffers[2].data(), bytes) != 0 || std::memcmp (buffers[1].data(), buffers[3].data(), bytes) != 0)
            return T8 ("der Ton hat sich verändert");
        if (n < block)
            return {};
    }
}

juce::Result Metadata::write (const juce::File& file, const Metadata& wanted)
{
    if (! file.existsAsFile())    return juce::Result::fail (T8 ("Datei nicht gefunden"));
    if (! file.hasWriteAccess())  return juce::Result::fail (T8 ("Datei ist schreibgeschützt"));

    // Der Name beginnt mit "._", damit der Abgleich der Musikordner die Kopie übersieht.
    const auto copy = file.getSiblingFile ("._djing-" + juce::String::toHexString (juce::Random::getSystemRandom().nextInt64()) + file.getFileExtension());
    const juce::ScopeGuard cleanUp { [&] { copy.deleteFile(); } };
    // Unverändertes nicht anfassen, z. B. mehrere Interpreten oder Titel, die nur aus dem Dateinamen stammen.
    const auto now = readTags (file);
    tagfile::Changes changes;
    bool any = false;
    for (const auto& [field, before, after] : { std::tuple { tagfile::title, now.title, wanted.title.trim() }, { tagfile::artist, now.artist, wanted.artist.trim() },
                                                { tagfile::album, now.album, wanted.album.trim() }, { tagfile::genre, now.genre, wanted.genre.trim() } })
        if (before != after) { changes[(size_t) field] = after; any = true; }
    if (! any)
        return juce::Result::ok();

    if (tagfile::handles (file))
    {
        if (const auto problem = tagfile::rewrite (file, copy, changes); problem.isNotEmpty())
            return juce::Result::fail (problem);
    }
    else
    {
        if (! CopyFileW (file.getFullPathName().toWideCharPointer(), copy.getFullPathName().toWideCharPointer(), TRUE))
            return juce::Result::fail (T8 ("Keine Kopie möglich, ist genug Platz auf dem Laufwerk?"));
        ComPtr<IPropertyStore> store;
        if (FAILED (SHGetPropertyStoreFromParsingName (copy.getFullPathName().toWideCharPointer(), nullptr, GPS_READWRITE, IID_PPV_ARGS (&store))))
            return juce::Result::fail (T8 ("In dieses Dateiformat kann Windows keine Tags schreiben"));
        const PROPERTYKEY* const keys[] { &PKEY_Title, &PKEY_Music_Artist, &PKEY_Music_AlbumTitle, &PKEY_Music_Genre };
        for (size_t i = 0; i < changes.size(); ++i)
        {
            if (! changes[i].has_value()) continue;
            PROPVARIANT v;
            PropVariantInit (&v);
            const auto* text = changes[i]->toWideCharPointer();
            HRESULT hr = S_OK;
            if (changes[i]->isNotEmpty())
                hr = i == tagfile::artist || i == tagfile::genre ? InitPropVariantFromStringVector (&text, 1, &v) : InitPropVariantFromString (text, &v);
            if (SUCCEEDED (hr))
                hr = store->SetValue (*keys[i], v);
            PropVariantClear (&v);
            if (FAILED (hr))
                return juce::Result::fail (T8 ("Dieses Dateiformat kann die Angabe nicht speichern"));
        }
        if (FAILED (store->Commit()))
            return juce::Result::fail (T8 ("Tags ließen sich nicht schreiben"));
    }
    {
        // Windows trennt am Strichpunkt in mehrere Interpreten, getText verbindet sie mit Komma.
        const auto plain = [] (const juce::String& s) { return s.replaceCharacter (';', ',').removeCharacters (" "); };
        const auto after = readTags (copy);
        if (plain (after.title) != plain (wanted.title) || plain (after.artist) != plain (wanted.artist) || plain (after.album) != plain (wanted.album) || plain (after.genre) != plain (wanted.genre))
            return juce::Result::fail (T8 ("Die Tags kamen nicht richtig in der Datei an"));
    }
    if (const auto problem = compareSound (file, copy); problem.isNotEmpty())
        return juce::Result::fail (T8 ("Prüfung fehlgeschlagen: ") + problem);

    // Tauscht in einem Schritt; Rechte und Erstelldatum bleiben.
    if (! ReplaceFileW (file.getFullPathName().toWideCharPointer(), copy.getFullPathName().toWideCharPointer(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr, nullptr))
        return juce::Result::fail (T8 ("Die Datei wird gerade benutzt, bitte gleich noch einmal versuchen"));
    return juce::Result::ok();
}

juce::Image Metadata::readCover (const juce::File& file)
{
    if (auto store = openStore (file))
    {
        PROPVARIANT v;
        PropVariantInit (&v);
        juce::MemoryBlock data;
        if (SUCCEEDED (store->GetValue (PKEY_ThumbnailStream, &v)) && v.vt == VT_STREAM && v.pStream != nullptr)
        {
            char buffer[16384];
            ULONG got = 0;
            while (data.getSize() < 32u * 1024u * 1024u && SUCCEEDED (v.pStream->Read (buffer, sizeof (buffer), &got)) && got > 0)
                data.append (buffer, got);
        }
        PropVariantClear (&v);
        if (data.getSize() > 0)
            if (auto image = juce::ImageFileFormat::loadFrom (data.getData(), data.getSize()); image.isValid())
                return image;
    }
    for (auto* name : { "cover.jpg", "folder.jpg", "cover.png", "folder.png" })
        if (const auto f = file.getSiblingFile (name); f.existsAsFile())
            return juce::ImageFileFormat::loadFrom (f);
    return {};
}
}
