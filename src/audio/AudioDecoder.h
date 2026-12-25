#pragma once
#include <juce_audio_formats/juce_audio_formats.h>
#include <memory>

namespace dj
{
/** Sequentieller Stereo-Dekoder. Nur von einem Hintergrund-Thread verwenden. */
class AudioDecoder
{
public:
    virtual ~AudioDecoder() = default;
    virtual double sampleRate() const = 0;
    virtual std::int64_t estimatedFrames() const = 0;

    /** Eingebetteter Text wie title oder artist, sonst leer. */
    virtual juce::String tag (const juce::String&) const { return {}; }

    /** Liefert die Zahl gelesener Frames, 0 am Ende, -1 bei einem Lesefehler. */
    virtual int read (float* left, float* right, int maxFrames) = 0;

    /** WAV, AIFF, FLAC, OGG über JUCE; MP3, AAC, M4A, WMA über Media Foundation. */
    static std::unique_ptr<AudioDecoder> open (const juce::File&, juce::String& error);
    /** Tonspur eines Videos; auch Formate, die nicht als Musik geladen werden. */
    static std::unique_ptr<AudioDecoder> openVideo (const juce::File&, juce::String& error);
    static bool isSupported (const juce::File&);
    static juce::String fileChooserPattern();
};

/** Hält COM und Media Foundation auf dem aktuellen Thread offen. */
struct MediaFoundationScope
{
    MediaFoundationScope();
    ~MediaFoundationScope();
    /** Windows gibt bei jeder unlesbaren Datei Systemobjekte nicht zurück; daher wird jede nur einmal versucht, bis sie sich ändert. */
    static bool isKnownBad (const juce::File&);
    static void rememberBad (const juce::File&, long result);
    bool comOk = false, mfOk = false;
};
}
