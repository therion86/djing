#include "MetadataReader.h"
#include "audio/AudioDecoder.h"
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

Metadata Metadata::read (const juce::File& file)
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

    // Formate ohne Windows-Unterstützung (AIFF, teils OGG): eingebettete Kommentare und Länge aus dem Dekoder.
    if (m.duration <= 0.0 || (m.title.isEmpty() && file.hasFileExtension ("ogg;flac")))
    {
        juce::String error;
        if (const auto decoder = AudioDecoder::open (file, error))
        {
            m.duration = (double) decoder->estimatedFrames() / decoder->sampleRate();
            const auto tag = [&] (const char* name) { return decoder->tag (name); };
            if (m.title.isEmpty())  m.title = tag ("title");
            if (m.artist.isEmpty()) m.artist = tag ("artist");
            if (m.album.isEmpty())  m.album = tag ("album");
            if (m.genre.isEmpty())  m.genre = tag ("genre");
        }
    }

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
