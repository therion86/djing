#include "PerformanceMonitor.h"
#include <windows.h>
#include <psapi.h>
#include <algorithm>

namespace dj
{
static std::uint64_t toTicks (FILETIME t) { return (std::uint64_t (t.dwHighDateTime) << 32) | t.dwLowDateTime; }

static void readTimes (std::uint64_t& process, std::uint64_t& wall)
{
    FILETIME created {}, exited {}, kernel {}, user {}, now {};
    GetProcessTimes (GetCurrentProcess(), &created, &exited, &kernel, &user);
    GetSystemTimePreciseAsFileTime (&now);
    process = toTicks (kernel) + toTicks (user);
    wall = toTicks (now);
}

PerformanceMonitor::PerformanceMonitor()
{
    numProcessors = std::max (1ul, GetActiveProcessorCount (ALL_PROCESSOR_GROUPS));
    readTimes (lastProcessTime, lastWallTime);
}

PerformanceMonitor::Sample PerformanceMonitor::update()
{
    std::uint64_t process = 0, wall = 0;
    readTimes (process, wall);

    Sample s;
    if (wall > lastWallTime)
        s.cpu = std::clamp (double (process - lastProcessTime) / double (wall - lastWallTime) / numProcessors, 0.0, 1.0);
    lastProcessTime = process;
    lastWallTime = wall;

    PROCESS_MEMORY_COUNTERS_EX memory {};
    if (GetProcessMemoryInfo (GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*> (&memory), sizeof (memory)))
        s.memoryMB = double (memory.PrivateUsage) / (1024.0 * 1024.0);
    return s;
}
}
