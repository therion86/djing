#pragma once
#include <cstdint>

namespace dj
{
/** Misst CPU-Last (0..1, bezogen auf alle Kerne) und Speicher dieses Prozesses. */
class PerformanceMonitor
{
public:
    struct Sample { double cpu = 0.0; double memoryMB = 0.0; };

    PerformanceMonitor();
    Sample update();

private:
    std::uint64_t lastProcessTime = 0, lastWallTime = 0;
    unsigned numProcessors = 1;
};
}
