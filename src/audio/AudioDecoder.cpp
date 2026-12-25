#include "AudioDecoder.h"
#include "core/Text.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>
#include <wrl/client.h>
#include <map>

namespace dj
{
using Microsoft::WRL::ComPtr;

MediaFoundationScope::MediaFoundationScope()
{
    comOk = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED));
    mfOk = SUCCEEDED (MFStartup (MF_VERSION, MFSTARTUP_LITE));
}

MediaFoundationScope::~MediaFoundationScope()
{
    if (mfOk) MFShutdown();
    if (comOk) CoUninitialize();
}

namespace
{
struct BadFiles { juce::CriticalSection lock; std::map<juce::String, juce::String> files; };
BadFiles& badFiles() { static BadFiles b; return b; }
juce::String stampOf (const juce::File& f) { return juce::String (f.getSize()) + "|" + juce::String (f.getLastModificationTime().toMilliseconds()); }
}

bool MediaFoundationScope::isKnownBad (const juce::File& f)
{
    auto& b = badFiles();
    const juce::ScopedLock sl (b.lock);
    const auto it = b.files.find (f.getFullPathName());
    return it != b.files.end() && it->second == stampOf (f);
}

void MediaFoundationScope::rememberBad (const juce::File& f, long result)
{
    if (((unsigned long) result & 0xffff0000ul) != 0xc00d0000ul)        // nur "Format unbekannt oder defekt", keine Lesefehler
        return;
    auto& b = badFiles();
    const juce::ScopedLock sl (b.lock);
    b.files[f.getFullPathName()] = stampOf (f);
}

namespace
{
const juce::StringArray juceExtensions { ".wav", ".aif", ".aiff", ".aifc", ".flac", ".ogg" };
const juce::StringArray mfExtensions { ".mp3", ".m4a", ".aac", ".mp4", ".wma" };

class JuceDecoder : public AudioDecoder
{
public:
    explicit JuceDecoder (std::unique_ptr<juce::AudioFormatReader> r) : reader (std::move (r)) {}
    double sampleRate() const override            { return reader->sampleRate; }
    std::int64_t estimatedFrames() const override { return reader->lengthInSamples; }

    /** JUCE liest Vorbis-Kommentare Byte für Byte; sie sind aber UTF-8. */
    static juce::String repaired (const juce::String& s)
    {
        std::string bytes;
        for (auto p = s.getCharPointer(); ! p.isEmpty();)
        {
            const auto c = p.getAndAdvance();
            if (c > 0xff) return s;             // war schon richtig
            bytes.push_back ((char) (unsigned char) c);
        }
        return juce::CharPointer_UTF8::isValidString (bytes.data(), (int) bytes.size()) ? juce::String::fromUTF8 (bytes.data(), (int) bytes.size()) : s;
    }

    juce::String tag (const juce::String& name) const override
    {
        // OGG: "id3title"; FLAC und andere: "TITLE" bzw. "title"
        for (const auto& key : reader->metadataValues.getAllKeys())
            if (key.equalsIgnoreCase (name) || key.equalsIgnoreCase ("id3" + name))
                return repaired (reader->metadataValues[key]).trim();
        return {};
    }

    int read (float* left, float* right, int maxFrames) override
    {
        const int n = (int) juce::jmin ((std::int64_t) maxFrames, reader->lengthInSamples - position);
        if (n <= 0)
            return 0;
        float* channels[] { left, right };
        juce::AudioBuffer<float> buffer (channels, 2, n);
        if (! reader->read (&buffer, 0, n, position, true, true))
            return -1;
        position += n;
        return n;
    }

private:
    std::unique_ptr<juce::AudioFormatReader> reader;
    std::int64_t position = 0;
};

class MediaFoundationDecoder : public AudioDecoder
{
public:
    bool open (const juce::File& file)
    {
        ComPtr<IMFByteStream> bytes;
        if (! scope.mfOk || MediaFoundationScope::isKnownBad (file) || FAILED (MFCreateFile (MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST, MF_FILEFLAGS_NONE, file.getFullPathName().toWideCharPointer(), &bytes)))
            return false;
        if (ComPtr<IMFAttributes> a; SUCCEEDED (bytes.As (&a)))
            a->SetString (MF_BYTESTREAM_ORIGIN_NAME, file.getFullPathName().toWideCharPointer());
        if (const auto result = MFCreateSourceReaderFromByteStream (bytes.Get(), nullptr, &reader); FAILED (result))
        {
            bytes->Close();
            MediaFoundationScope::rememberBad (file, result);
            return false;
        }

        constexpr DWORD stream = (DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM;
        ComPtr<IMFMediaType> type;
        if (FAILED (reader->SetStreamSelection ((DWORD) MF_SOURCE_READER_ALL_STREAMS, FALSE))
            || FAILED (reader->SetStreamSelection (stream, TRUE))
            || FAILED (MFCreateMediaType (&type))
            || FAILED (type->SetGUID (MF_MT_MAJOR_TYPE, MFMediaType_Audio))
            || FAILED (type->SetGUID (MF_MT_SUBTYPE, MFAudioFormat_Float))
            || FAILED (reader->SetCurrentMediaType (stream, nullptr, type.Get())))
            return false;

        // Ersten Block sofort dekodieren: HE-AAC meldet die wahre Abtastrate erst jetzt.
        if (! fetch() || rate == 0)
            return false;

        PROPVARIANT duration;
        PropVariantInit (&duration);
        if (SUCCEEDED (reader->GetPresentationAttribute ((DWORD) MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &duration)) && duration.vt == VT_UI8)
            estimate = (std::int64_t) ((double) duration.uhVal.QuadPart * 1.0e-7 * rate);
        PropVariantClear (&duration);
        return true;
    }

    double sampleRate() const override            { return rate; }
    std::int64_t estimatedFrames() const override { return estimate; }

    int read (float* left, float* right, int maxFrames) override
    {
        int done = 0;
        while (done < maxFrames)
        {
            if (cursor >= pending.size())
            {
                if (ended)
                    break;
                if (! fetch())
                    return done > 0 ? done : (failed ? -1 : 0);
                continue;
            }
            const auto frames = juce::jmin ((size_t) (maxFrames - done), (pending.size() - cursor) / channels);
            for (size_t i = 0; i < frames; ++i, cursor += channels)
            {
                left[done + (int) i] = pending[cursor];
                right[done + (int) i] = pending[cursor + (channels > 1 ? 1 : 0)];
            }
            done += (int) frames;
        }
        return done;
    }

private:
    bool fetch()
    {
        pending.clear();
        cursor = 0;
        while (pending.empty())
        {
            DWORD flags = 0;
            ComPtr<IMFSample> sample;
            if (FAILED (reader->ReadSample ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &sample)) || (flags & MF_SOURCE_READERF_ERROR))
            {
                failed = ended = true;
                return false;
            }
            if (channels == 0 || (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED))
            {
                ComPtr<IMFMediaType> type;
                UINT32 newRate = 0, newChannels = 0;
                if (FAILED (reader->GetCurrentMediaType ((DWORD) MF_SOURCE_READER_FIRST_AUDIO_STREAM, &type))
                    || FAILED (type->GetUINT32 (MF_MT_AUDIO_SAMPLES_PER_SECOND, &newRate))
                    || FAILED (type->GetUINT32 (MF_MT_AUDIO_NUM_CHANNELS, &newChannels)) || newChannels == 0
                    || (rate != 0 && newRate != rate))      // Ratenwechsel mitten im Stück wird nicht unterstützt
                {
                    failed = ended = true;
                    return false;
                }
                rate = newRate;
                channels = newChannels;
            }
            if (sample != nullptr)
            {
                ComPtr<IMFMediaBuffer> buffer;
                BYTE* data = nullptr;
                DWORD bytes = 0;
                if (SUCCEEDED (sample->ConvertToContiguousBuffer (&buffer)) && SUCCEEDED (buffer->Lock (&data, nullptr, &bytes)))
                {
                    const auto* f = reinterpret_cast<const float*> (data);
                    pending.assign (f, f + bytes / sizeof (float) / channels * channels);
                    buffer->Unlock();
                }
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
            {
                ended = true;
                return ! pending.empty();
            }
        }
        return true;
    }

    MediaFoundationScope scope;     // muss den Reader überleben
    ComPtr<IMFSourceReader> reader;
    std::vector<float> pending;
    size_t cursor = 0, channels = 0;
    UINT32 rate = 0;
    std::int64_t estimate = 0;
    bool ended = false, failed = false;
};
}

bool AudioDecoder::isSupported (const juce::File& f)
{
    const auto e = f.getFileExtension();
    return juceExtensions.contains (e, true) || mfExtensions.contains (e, true);
}

juce::String AudioDecoder::fileChooserPattern()
{
    return "*" + juceExtensions.joinIntoString (";*") + ";*" + mfExtensions.joinIntoString (";*");
}

std::unique_ptr<AudioDecoder> AudioDecoder::openVideo (const juce::File& file, juce::String& error)
{
    if (isSupported (file)) return open (file, error);
    auto decoder = std::make_unique<MediaFoundationDecoder>();
    if (decoder->open (file)) return decoder;
    error = T8 ("Das Video hat keine lesbare Tonspur: ") + file.getFileName();
    return nullptr;
}

std::unique_ptr<AudioDecoder> AudioDecoder::open (const juce::File& file, juce::String& error)
{
    if (! file.existsAsFile())
    {
        error = "Datei nicht gefunden: " + file.getFullPathName();
        return nullptr;
    }
    if (mfExtensions.contains (file.getFileExtension(), true))
    {
        auto decoder = std::make_unique<MediaFoundationDecoder>();
        if (decoder->open (file))
            return decoder;
    }
    else if (juceExtensions.contains (file.getFileExtension(), true))
    {
        juce::AudioFormatManager formats;
        formats.registerFormat (new juce::WavAudioFormat(), true);
        formats.registerFormat (new juce::AiffAudioFormat(), false);
        formats.registerFormat (new juce::FlacAudioFormat(), false);
        formats.registerFormat (new juce::OggVorbisAudioFormat(), false);
        if (std::unique_ptr<juce::AudioFormatReader> reader { formats.createReaderFor (file) };
            reader != nullptr && reader->sampleRate > 0.0 && reader->numChannels > 0)
            return std::make_unique<JuceDecoder> (std::move (reader));
    }
    else
    {
        error = T8 ("Dateiformat wird nicht unterstützt: ") + file.getFileName();
        return nullptr;
    }
    error = T8 ("Datei ist beschädigt oder nicht lesbar: ") + file.getFileName();
    return nullptr;
}
}
