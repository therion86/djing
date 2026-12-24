#include "GpuMonitor.h"
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <map>
#include <string>
#include <vector>

namespace dj
{
GpuMonitor::GpuMonitor() : Thread ("Djing GPU-Messung") { startThread (Priority::background); }
GpuMonitor::~GpuMonitor() { signalThreadShouldExit(); notify(); stopThread (5000); }

void GpuMonitor::run()
{
    PDH_HQUERY query = nullptr;
    PDH_HCOUNTER counter = nullptr;
    if (PdhOpenQueryW (nullptr, 0, &query) != ERROR_SUCCESS)
        return;
    if (PdhAddEnglishCounterW (query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &counter) == ERROR_SUCCESS)
    {
        PdhCollectQueryData (query);
        std::vector<BYTE> buffer;
        while (! threadShouldExit())
        {
            wait (1000);
            DWORD size = 0, count = 0;
            if (threadShouldExit() || PdhCollectQueryData (query) != ERROR_SUCCESS
                || PdhGetFormattedCounterArrayW (counter, PDH_FMT_DOUBLE, &size, &count, nullptr) != (PDH_STATUS) PDH_MORE_DATA)
                continue;
            buffer.resize (size);
            auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*> (buffer.data());
            if (PdhGetFormattedCounterArrayW (counter, PDH_FMT_DOUBLE, &size, &count, items) != ERROR_SUCCESS)
                continue;
            // Name: pid_1234_luid_0x.._0x.._phys_0_eng_3_engtype_VideoDecode. Je Einheit über alle Programme summieren.
            std::map<std::wstring, double> engines;
            for (DWORD i = 0; i < count; ++i)
            {
                const std::wstring name (items[i].szName);
                if (const auto p = name.find (L"luid_"); p != std::wstring::npos && items[i].FmtValue.CStatus == ERROR_SUCCESS)
                    engines[name.substr (p)] += items[i].FmtValue.doubleValue;
            }
            double top = 0.0;
            for (auto& [name, load] : engines) top = juce::jmax (top, load);
            value = juce::jlimit (0.0, 1.0, top * 0.01);
        }
    }
    PdhCloseQuery (query);
}
}
