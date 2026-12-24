#pragma once
#include "BoundControls.h"
#include "audio/AudioServices.h"
#include "diagnostics/GpuMonitor.h"
#include "diagnostics/PerformanceMonitor.h"

namespace dj
{
class TopBar : public juce::Component, private juce::Timer
{
public:
    explicit TopBar (ControlRegistry&);
    std::function<void()> onOpenSettings;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override { repaint(); }
    std::vector<std::unique_ptr<BoundButton>> buttons;
    juce::TextButton settings { "Einstellungen" };
};

/** Zeigt ausschließlich echte Messwerte; noch nicht messbare Größen erscheinen als "–". */
class StatusBar : public juce::Component, private juce::Timer
{
public:
    explicit StatusBar (AudioServices&);
    void setMessage (const juce::String&);
    void paint (juce::Graphics&) override;

private:
    void timerCallback() override;
    AudioServices& audio;
    PerformanceMonitor monitor;
    GpuMonitor gpu;
    PerformanceMonitor::Sample sample;
    juce::String message;
    bool hasSample = false;
    int messageSeconds = 0;
};
}
