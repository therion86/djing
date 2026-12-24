#pragma once
#include <juce_core/juce_core.h>
#include <windows.h>
#include <d3d11_4.h>
#include <mfobjects.h>
#include <wrl/client.h>
#include <memory>

struct IMFDXGIDeviceManager;

namespace dj
{
/** Direct3D-Gerät der Video-Engine. Render- und Dekoder-Threads teilen es sich. */
struct Gpu
{
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context;
    Microsoft::WRL::ComPtr<IMFDXGIDeviceManager> manager;       // leer = Dekodierung nur mit der CPU
    bool software = false;

    ~Gpu();
    /** nullptr, wenn gar kein Grafikgerät nutzbar ist. Benötigt Media Foundation (siehe MediaFoundationScope). */
    static std::shared_ptr<Gpu> create();
};
}
