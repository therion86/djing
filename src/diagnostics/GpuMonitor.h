#pragma once
#include <juce_core/juce_core.h>
#include <atomic>

namespace dj
{
/** Auslastung der Grafikkarte wie im Task-Manager (am stärksten belegte Einheit, alle Programme). Misst einmal je Sekunde auf eigenem Thread. */
class GpuMonitor : private juce::Thread
{
public:
    GpuMonitor();
    ~GpuMonitor() override;
    /** 0..1; negativ = nicht messbar. */
    double get() const noexcept { return value.load(); }
private:
    void run() override;
    std::atomic<double> value { -1.0 };
};
}
