#include "HidDevice.h"
#include <windows.h>
#include <setupapi.h>
#include <hidsdi.h>

namespace dj
{
std::vector<HidInfo> HidInfo::all()
{
    std::vector<HidInfo> list;
    GUID guid;
    HidD_GetHidGuid (&guid);
    const auto set = SetupDiGetClassDevsW (&guid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (set == INVALID_HANDLE_VALUE)
        return list;
    SP_DEVICE_INTERFACE_DATA data { sizeof (data) };
    for (DWORD i = 0; SetupDiEnumDeviceInterfaces (set, nullptr, &guid, i, &data); ++i)
    {
        DWORD size = 0;
        SetupDiGetDeviceInterfaceDetailW (set, &data, nullptr, 0, &size, nullptr);
        std::vector<std::max_align_t> buffer (size / sizeof (std::max_align_t) + 1);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*> (buffer.data());
        detail->cbSize = sizeof (*detail);
        if (! SetupDiGetDeviceInterfaceDetailW (set, &data, detail, size, nullptr, nullptr))
            continue;
        HidInfo info;
        info.path = detail->DevicePath;
        info.vendor = info.path.fromFirstOccurrenceOf ("vid_", false, true).substring (0, 4).getHexValue32();
        info.product = info.path.fromFirstOccurrenceOf ("pid_", false, true).substring (0, 4).getHexValue32();
        list.push_back (std::move (info));
    }
    SetupDiDestroyDeviceInfoList (set);
    return list;
}

juce::String djVendorName (int vendor)
{
    switch (vendor)
    {
        case 0x17cc: return "Native Instruments";
        case 0x08e4: return "Pioneer DJ";
        case 0x2b73: return "AlphaTheta / Pioneer DJ";
        case 0x15e4: return "Numark / Denon DJ";
        case 0x154e: return "Denon DJ";
        case 0x06f8: return "Hercules";
        case 0x0582: return "Roland";
        case 0x1397: return "Behringer";
        case 0x200c: return "Reloop";
        default:     return {};
    }
}

HidDevice::HidDevice (void* h, int in, int out, int feature)
    : Thread ("Djing HID"), handle (h), writeEvent (CreateEventW (nullptr, FALSE, FALSE, nullptr)), stopEvent (CreateEventW (nullptr, TRUE, FALSE, nullptr)),
      inputSize (in), outputSize (out), featureSize (feature) {}

std::unique_ptr<HidDevice> HidDevice::open (const juce::String& path)
{
    const auto h = CreateFileW (path.toWideCharPointer(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, nullptr);
    if (h == INVALID_HANDLE_VALUE)
        return nullptr;
    PHIDP_PREPARSED_DATA prepared = nullptr;
    HIDP_CAPS caps {};
    if (! HidD_GetPreparsedData (h, &prepared) || HidP_GetCaps (prepared, &caps) != HIDP_STATUS_SUCCESS || caps.InputReportByteLength == 0)
    {
        if (prepared != nullptr) HidD_FreePreparsedData (prepared);
        CloseHandle (h);
        return nullptr;
    }
    HidD_FreePreparsedData (prepared);
    return std::unique_ptr<HidDevice> (new HidDevice (h, caps.InputReportByteLength, caps.OutputReportByteLength, caps.FeatureReportByteLength));
}

HidDevice::~HidDevice()
{
    stop();
    CloseHandle (handle);
    CloseHandle (writeEvent);
    CloseHandle (stopEvent);
}

void HidDevice::start (std::function<void (const Report&)> r, std::function<void()> l)
{
    reportCallback = std::move (r);
    lostCallback = std::move (l);
    ResetEvent (stopEvent);
    startThread (Priority::high);
}

void HidDevice::stop()
{
    signalThreadShouldExit();
    SetEvent (stopEvent);
    stopThread (5000);
}

bool HidDevice::readInput (int id, Report& r) const
{
    r.assign ((size_t) inputSize, 0);
    r[0] = (std::uint8_t) id;
    return HidD_GetInputReport (handle, r.data(), (ULONG) r.size()) != 0;
}

bool HidDevice::readFeature (int id, Report& r) const
{
    if (featureSize == 0)
        return false;
    r.assign ((size_t) featureSize, 0);
    r[0] = (std::uint8_t) id;
    return HidD_GetFeature (handle, r.data(), (ULONG) r.size()) != 0;
}

void HidDevice::write (const Report& r, int key)
{
    if (r.empty() || outputSize == 0)
        return;
    { const juce::ScopedLock sl (lock); auto& p = pending[key != 0 ? key : r[0]]; p = r; p.resize ((size_t) outputSize); }
    SetEvent (writeEvent);
}

void HidDevice::run()
{
    OVERLAPPED reading {}, writing {};
    reading.hEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);
    writing.hEvent = CreateEventW (nullptr, TRUE, FALSE, nullptr);
    Report input ((size_t) inputSize), output;
    bool readActive = false, writeActive = false, lost = false;
    int lastKey = std::numeric_limits<int>::min();

    const auto flush = [&]
    {
        if (writeActive || outputSize == 0)
            return;
        {
            const juce::ScopedLock sl (lock);
            if (pending.empty())
                return;
            // Reihum, damit ein oft geänderter Bericht die anderen nicht verdrängt
            auto next = pending.upper_bound (lastKey);
            if (next == pending.end()) next = pending.begin();
            lastKey = next->first;
            output = std::move (next->second);
            pending.erase (next);
        }
        ResetEvent (writing.hEvent);
        writeActive = WriteFile (handle, output.data(), (DWORD) output.size(), nullptr, &writing) || GetLastError() == ERROR_IO_PENDING;
        if (! writeActive) lost = GetLastError() == ERROR_DEVICE_NOT_CONNECTED;
    };

    while (! threadShouldExit() && ! lost)
    {
        if (! readActive)
        {
            ResetEvent (reading.hEvent);
            readActive = ReadFile (handle, input.data(), (DWORD) input.size(), nullptr, &reading) || GetLastError() == ERROR_IO_PENDING;
            if (! readActive) { lost = true; break; }
        }
        flush();
        HANDLE events[] { stopEvent, reading.hEvent, writeEvent, writing.hEvent };
        const auto which = WaitForMultipleObjects (writeActive ? 4 : 3, events, FALSE, INFINITE);
        DWORD bytes = 0;
        if (which == WAIT_OBJECT_0 + 1)
        {
            readActive = false;
            if (! GetOverlappedResult (handle, &reading, &bytes, FALSE)) lost = true;
            else if (bytes > 0) reportCallback (input);
        }
        else if (which == WAIT_OBJECT_0 + 3)
        {
            writeActive = false;
            GetOverlappedResult (handle, &writing, &bytes, FALSE);
        }
    }

    // Letzten Stand (LEDs aus) noch hinausschreiben, dann offene Vorgänge beenden.
    DWORD bytes = 0;
    if (! lost)
    {
        for (int i = 0; i < 16; ++i)
        {
            if (writeActive && WaitForSingleObject (writing.hEvent, 200) != WAIT_OBJECT_0) break;
            writeActive = false;
            flush();
            if (! writeActive) break;
        }
    }
    CancelIo (handle);
    if (readActive)  GetOverlappedResult (handle, &reading, &bytes, TRUE);
    if (writeActive) GetOverlappedResult (handle, &writing, &bytes, TRUE);
    CloseHandle (reading.hEvent);
    CloseHandle (writing.hEvent);
    if (lost && ! threadShouldExit())
        lostCallback();
}
}
