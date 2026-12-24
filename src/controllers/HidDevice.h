#pragma once
#include <juce_core/juce_core.h>
#include <functional>

namespace dj
{
struct HidInfo
{
    juce::String path;
    int vendor = 0, product = 0;
    static std::vector<HidInfo> all();
};

/** Herstellername zu einer USB-Kennung, leer = nicht als DJ-Hersteller bekannt. */
juce::String djVendorName (int vendor);

/** Liest Berichte eines HID-Geräts auf eigenem Thread und schreibt Ausgaben (LEDs). */
class HidDevice : private juce::Thread
{
public:
    using Report = std::vector<std::uint8_t>;       // erstes Byte = Berichtsnummer

    static std::unique_ptr<HidDevice> open (const juce::String& path);
    ~HidDevice() override;

    /** onReport und onLost laufen auf dem Geräte-Thread. */
    void start (std::function<void (const Report&)> onReport, std::function<void()> onLost);
    void stop();

    bool readInput (int report, Report&) const;     // aktuelle Stellung aller Regler
    bool readFeature (int report, Report&) const;
    void write (const Report&);                     // nur der letzte Stand zählt, blockiert nicht
    int outputLength() const { return outputSize; }

private:
    HidDevice (void* handle, int input, int output, int feature);
    void run() override;

    void *const handle, *const writeEvent, *const stopEvent;
    const int inputSize, outputSize, featureSize;
    std::function<void (const Report&)> reportCallback;
    std::function<void()> lostCallback;
    juce::CriticalSection lock;
    Report pending;
    bool hasPending = false;
};
}
