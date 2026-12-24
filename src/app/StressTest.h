#pragma once
#include "AppContext.h"

namespace dj
{
/**
    Bedient das laufende Programm zufällig, aber wiederholbar: Decks, Regler, Bibliothek, Clips, Mapping, Audiogerät.
    Schreibt jede Minute Speicher, Handles, Aussetzer und Bildrate mit. Nur zusammen mit --data-dir.
    Material: <Ordner>/musik und <Ordner>/videos. Stroboskop, Licht-Ausgabe und Master-Lautstärke bleiben unberührt.
*/
class StressTest : private juce::Timer
{
public:
    StressTest (AppContext&, const juce::File& folder, double minutes, const juce::String& videoMonitor, bool switchDevice, std::function<void (bool ok)> done);
    ~StressTest() override { stopTimer(); }
private:
    void timerCallback() override;
    void act();
    void measure();
    juce::File any (const juce::Array<juce::File>& a) { return a.isEmpty() ? juce::File() : a[random.nextInt (a.size())]; }

    struct Numbers { double memoryMB = 0.0, gpuMB = 0.0; int handles = 0, gdi = 0, user = 0, threads = 0; };
    static Numbers readNumbers();

    AppContext& app;
    const juce::File log;
    const double endMs;
    const juce::String monitor;
    const bool switchDevice;
    std::function<void (bool)> done;
    juce::Random random { 4711 };
    juce::Array<juce::File> songs, videos;
    std::vector<Control*> controls;
    std::vector<Numbers> samples;
    juce::int64 actions = 0;
    juce::String lastAction;            // im Speicherabbild nach einem Absturz sichtbar
    double startMs, nextMeasure, lastTick, longestGap = 0.0;
};
}
