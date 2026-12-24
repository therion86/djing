#include "DeviceTest.h"
#include "audio/AudioDevices.h"
#include "core/ControlCatalog.h"
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <propsys.h>
#include <propkeydef.h>
#include <functiondiscoverykeys_devpkey.h>
#include <wrl/client.h>
#include <iostream>
#include <thread>

using namespace dj;

namespace
{
/** Greift per WASAPI-Loopback ab, was der Windows-Mischer an das Gerät gibt (unabhängig von JUCE und Kabeltreibern). */
struct LoopbackCapture
{
    using Client = Microsoft::WRL::ComPtr<IAudioClient>;

    LoopbackCapture (const juce::String& deviceName)
    {
        thread = std::thread ([this, deviceName] { run (deviceName); });
    }
    ~LoopbackCapture() { finish(); }
    void finish() { stop = true; if (thread.joinable()) thread.join(); }

    void run (const juce::String& name)
    {
        using Microsoft::WRL::ComPtr;
        const auto com = CoInitializeEx (nullptr, COINIT_MULTITHREADED);
        {
            ComPtr<IMMDeviceEnumerator> enumerator;
            ComPtr<IMMDeviceCollection> list;
            ComPtr<IMMDevice> found;
            UINT count = 0;
            CoCreateInstance (__uuidof (MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS (&enumerator));
            enumerator->EnumAudioEndpoints (eRender, DEVICE_STATE_ACTIVE, &list);
            list->GetCount (&count);
            for (UINT i = 0; i < count; ++i)
            {
                ComPtr<IMMDevice> d; ComPtr<IPropertyStore> props; PROPVARIANT v;
                PropVariantInit (&v);
                list->Item (i, &d);
                d->OpenPropertyStore (STGM_READ, &props);
                props->GetValue (PKEY_Device_FriendlyName, &v);
                if (v.vt == VT_LPWSTR && name == juce::String (v.pwszVal)) found = d;
                PropVariantClear (&v);
            }
            Client client; ComPtr<IAudioCaptureClient> capture; WAVEFORMATEX* format = nullptr;
            if (found != nullptr && SUCCEEDED (found->Activate (__uuidof (IAudioClient), CLSCTX_ALL, nullptr, (void**) client.GetAddressOf()))
                && SUCCEEDED (client->GetMixFormat (&format)) && format->wBitsPerSample == 32
                && SUCCEEDED (client->Initialize (AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 10000000, 0, format, nullptr))
                && SUCCEEDED (client->GetService (IID_PPV_ARGS (&capture))) && SUCCEEDED (client->Start()))
            {
                rate = format->nSamplesPerSec;
                while (! stop)
                {
                    juce::Thread::sleep (5);
                    BYTE* data = nullptr; UINT32 n = 0; DWORD flags = 0;
                    while (capture->GetBuffer (&data, &n, &flags, nullptr, nullptr) == S_OK)
                    {
                        if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY) ++discontinuities;
                        for (UINT32 i = 0; i < n; ++i)
                            samples.push_back ((flags & AUDCLNT_BUFFERFLAGS_SILENT) ? 0.0f : reinterpret_cast<const float*> (data)[i * format->nChannels]);
                        capture->ReleaseBuffer (n);
                    }
                }
                client->Stop();
            }
            CoTaskMemFree (format);
        }
        if (SUCCEEDED (com)) CoUninitialize();
    }

    std::vector<float> samples;
    double rate = 0.0;
    int discontinuities = 0;
    std::atomic<bool> stop { false };
    std::thread thread;
};
}

int runDeviceTool (const juce::StringArray& args)
{
    const auto dir = juce::File::createTempFile ("djing-device");
    int result = 0;
    {
        SettingsManager settings (dir.getChildFile ("s.json"));
        ControlRegistry registry;
        registerAllControls (registry);
        AudioEngine engine (registry);
        AudioDevices devices (engine, registry, settings);

        if (args.contains ("--list-devices"))
        {
            for (auto& t : devices.getTypeNames())
                for (auto& d : devices.getDeviceNames (t))
                    std::cout << t << " | " << d << std::endl;
        }
        else
        {
            const int i = args.indexOf ("--device-test");
            AudioDevices::Config config { args[i + 1], args[i + 2] };
            config.routing.phones = 1;
            if (const auto error = devices.apply (config); error.isNotEmpty())
            {
                std::cout << "FEHLER " << error << std::endl;
                dir.deleteRecursively();
                return 1;
            }
            auto* device = devices.getDevice();
            std::cout << devices.getStatusText() << ", Puffer " << device->getCurrentBufferSizeSamples() << ", Ausgaenge " << device->getOutputChannelNames().size() << std::endl;

            // Leiser 1-kHz-Ton (-30 dBFS), 44,1 kHz
            constexpr int frames = 44100 * 20;
            std::vector<float> x (frames);
            for (int k = 0; k < frames; ++k) x[(size_t) k] = 0.0316f * (float) std::sin (2.0 * std::numbers::pi * 1000.0 * k / 44100.0);
            auto track = std::make_shared<Track> (dir.getChildFile ("ton.wav"), 44100.0, frames);
            track->append (x.data(), x.data(), frames);
            track->finish();
            engine.deck (0).setTrack (track);
            juce::Thread::sleep (300);

            const bool silent = args.contains ("--silent");
            if (silent) { registry.get ("mixer.master").set (0.0); juce::Thread::sleep (300); }
            std::unique_ptr<LoopbackCapture> loopback;
            if (args.contains ("--loopback")) loopback = std::make_unique<LoopbackCapture> (config.device);

            registry.get ("deck.1.play").set (1.0);
            juce::Thread::sleep (500);
            engine.resetDropouts();
            const auto p0 = engine.deck (0).getPosition();
            juce::Thread::sleep (5000);
            const auto p1 = engine.deck (0).getPosition();
            const double speed = (p1.frame - p0.frame) / 44100.0 / ((p1.timeMs - p0.timeMs) * 0.001);
            const auto stats = engine.getStats();
            std::cout << "Tempo gegen Systemuhr " << speed << ", Aussetzer " << stats.dropouts << ", Last " << stats.load * 100.0f << " %" << std::endl;
            if (std::abs (speed - 1.0) > 0.01 || stats.dropouts > 0) result = 1;

            if (loopback != nullptr)
            {
                loopback->finish();
                const auto& x1 = loopback->samples;
                const int n = (int) loopback->rate * 4, start = (int) x1.size() - n - 4800;
                if (n == 0 || start < 1) { std::cout << "Loopback nicht verfuegbar" << std::endl; result = 1; }
                else
                {
                    const double w = 2.0 * std::numbers::pi * 1000.0 / loopback->rate;
                    double s = 0, c = 0, energy = 0;
                    int breaks = 0, last = -100;
                    for (int k = 0; k < n; ++k)
                    {
                        const double v = x1[(size_t) (start + k)];
                        s += v * std::sin (w * k); c += v * std::cos (w * k); energy += v * v;
                        // Ein reiner Sinus erfüllt x[k+1] - 2cos(w)x[k] + x[k-1] = 0; Abweichung = Unterbrechung.
                        if (std::abs (x1[(size_t) (start + k + 1)] - 2.0 * std::cos (w) * v + x1[(size_t) (start + k - 1)]) > 0.0005 && k - last > 100) { ++breaks; last = k; }
                    }
                    const double tone = 2.0 * std::hypot (s, c) / n;
                    std::cout << "Loopback 4 s: Ton " << 20.0 * std::log10 (std::max (tone, 1e-9)) << " dBFS, Reinheit "
                              << (energy > 0 ? 100.0 * tone * tone * n / 2.0 / energy : 0.0) << " %, Unterbrechungen " << breaks << std::endl;
                    if (breaks > 0) result = 1;
                }
            }
            registry.get ("deck.1.play").set (0.0);
            juce::Thread::sleep (100);
        }
    }
    dir.deleteRecursively();
    return result;
}

/** Audio-Setups ohne Hardware: speichern, neu laden, fehlendes Gerät. */
struct SetupTests : juce::UnitTest
{
    SetupTests() : UnitTest ("Audio-Setups") {}
    void runTest() override
    {
        using namespace dj;
        beginTest ("Speichern, umschalten, loeschen");
        const auto file = juce::File::createTempFile (".json");
        ControlRegistry r;
        registerAllControls (r);
        AudioEngine engine (r);
        {
            SettingsManager settings (file);
            AudioDevices devices (engine, r, settings);
            AudioDevices::Config club;
            club.type = "ASIO";
            club.device = "Gibt es nicht 4711";
            club.bufferSize = 128;
            club.routing.external = true;
            club.routing.decks = { 1, 0, -1, 2 };
            expect (devices.apply (club).isNotEmpty(), "fehlendes Geraet wird gemeldet");
            expect (engine.getMixer().external.load());
            devices.saveSetup ("Club");
            auto home = club;
            home.routing = {};
            home.routing.booth = 2;
            devices.apply (home);
            devices.saveSetup ("Zuhause");
            expect (! engine.getMixer().external.load());
            settings.save();
        }
        SettingsManager settings (file);
        AudioDevices devices (engine, r, settings);
        devices.openSaved();
        expect (devices.getConfig().routing.booth == 2 && devices.getSetupName() == "Zuhause");
        expect (devices.getSetupNames() == juce::StringArray { "Club", "Zuhause" });
        devices.loadSetup ("Club");
        const auto& c = devices.getConfig();
        expect (c.routing.external && c.routing.decks == std::array<int, 4> { 1, 0, -1, 2 } && c.bufferSize == 128 && c.device == "Gibt es nicht 4711");
        devices.deleteSetup ("Club");
        expect (devices.getSetupNames() == juce::StringArray { "Zuhause" });
        file.deleteFile();
    }
};
static SetupTests setupTests;
