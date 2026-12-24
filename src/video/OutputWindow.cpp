#include "OutputWindow.h"
#include "core/Text.h"
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wrl/client.h>

namespace dj
{
using Microsoft::WRL::ComPtr;

namespace
{
struct WindowState { bool displayChanged = false, closeRequested = false; };

LRESULT CALLBACK windowProc (HWND h, UINT message, WPARAM w, LPARAM l)
{
    auto* state = reinterpret_cast<WindowState*> (GetWindowLongPtrW (h, GWLP_USERDATA));
    switch (message)
    {
        case WM_NCCREATE:       SetWindowLongPtrW (h, GWLP_USERDATA, (LONG_PTR) reinterpret_cast<CREATESTRUCTW*> (l)->lpCreateParams); break;
        case WM_SETCURSOR:      SetCursor (nullptr); return TRUE;
        case WM_MOUSEACTIVATE:  return MA_NOACTIVATE;
        case WM_ERASEBKGND:     return 1;
        case WM_LBUTTONDBLCLK:
        case WM_CLOSE:          if (state != nullptr) state->closeRequested = true; return 0;
        case WM_DISPLAYCHANGE:  if (state != nullptr) state->displayChanged = true; break;
        default: break;
    }
    return DefWindowProcW (h, message, w, l);
}

const MonitorInfo* findMonitor (const std::vector<MonitorInfo>& all, const juce::String& name)
{
    for (auto& m : all)
        if (m.name == name)
            return &m;
    return nullptr;
}
}

std::vector<MonitorInfo> MonitorInfo::all()
{
    std::vector<MonitorInfo> list;
    const auto previous = SetThreadDpiAwarenessContext (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    EnumDisplayMonitors (nullptr, nullptr, [] (HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL
    {
        MONITORINFOEXW info {};
        info.cbSize = sizeof (info);
        if (GetMonitorInfoW (m, &info))
        {
            const auto& r = info.rcMonitor;
            reinterpret_cast<std::vector<MonitorInfo>*> (p)->push_back ({ juce::String (info.szDevice), juce::Rectangle<int>::leftTopRightBottom (r.left, r.top, r.right, r.bottom),
                                                                          (info.dwFlags & MONITORINFOF_PRIMARY) != 0 });
        }
        return TRUE;
    }, reinterpret_cast<LPARAM> (&list));
    SetThreadDpiAwarenessContext (previous);
    return list;
}

static DisplayMode toMode (const DEVMODEW& d) { return { (int) d.dmPelsWidth, (int) d.dmPelsHeight, (int) d.dmDisplayFrequency }; }
static DEVMODEW emptyMode() { DEVMODEW d {}; d.dmSize = sizeof (d); return d; }

std::vector<DisplayMode> MonitorInfo::modes (const juce::String& monitor)
{
    std::vector<DisplayMode> list;
    auto d = emptyMode();
    for (DWORD i = 0; EnumDisplaySettingsW (monitor.toWideCharPointer(), i, &d); ++i)
        if (const auto m = toMode (d); d.dmBitsPerPel == 32 && m.width >= 640 && std::find (list.begin(), list.end(), m) == list.end())
            list.push_back (m);
    std::sort (list.begin(), list.end(), [] (auto& a, auto& b) { return std::tuple (a.width * a.height, a.width, a.hertz) > std::tuple (b.width * b.height, b.width, b.hertz); });
    return list;
}

DisplayMode MonitorInfo::currentMode (const juce::String& monitor)
{
    auto d = emptyMode();
    return EnumDisplaySettingsW (monitor.toWideCharPointer(), ENUM_CURRENT_SETTINGS, &d) ? toMode (d) : DisplayMode {};
}

bool MonitorInfo::setMode (const juce::String& monitor, const DisplayMode& m)
{
    const auto* name = monitor.toWideCharPointer();
    if (m.isDefault())
        return ChangeDisplaySettingsExW (name, nullptr, nullptr, 0, nullptr) == DISP_CHANGE_SUCCESSFUL;
    if (currentMode (monitor) == m)
        return true;
    auto d = emptyMode();
    d.dmPelsWidth = (DWORD) m.width;
    d.dmPelsHeight = (DWORD) m.height;
    d.dmDisplayFrequency = (DWORD) m.hertz;
    d.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | (m.hertz > 0 ? DM_DISPLAYFREQUENCY : 0);
    return ChangeDisplaySettingsExW (name, &d, nullptr, CDS_TEST, nullptr) == DISP_CHANGE_SUCCESSFUL
        && ChangeDisplaySettingsExW (name, &d, nullptr, CDS_FULLSCREEN, nullptr) == DISP_CHANGE_SUCCESSFUL;
}

juce::String MonitorInfo::description() const
{
    juce::String place ("Hauptbildschirm");
    if (! primary)
        for (auto& m : all())
            if (m.primary)
                place = bounds.getRight() <= m.bounds.getX() ? "links" : bounds.getX() >= m.bounds.getRight() ? "rechts"
                      : bounds.getBottom() <= m.bounds.getY() ? "oben" : bounds.getY() >= m.bounds.getBottom() ? "unten" : "weiterer Bildschirm";
    return "Monitor " + place + T8 (" · ") + juce::String (bounds.getWidth()) + " x " + juce::String (bounds.getHeight());
}

//==============================================================================
struct OutputSurface::Pimpl
{
    ~Pimpl() { target.Reset(); chain.Reset(); if (window != nullptr) DestroyWindow (window); }
    WindowState state;
    HWND window = nullptr;
    ComPtr<IDXGISwapChain1> chain;
    ComPtr<ID3D11RenderTargetView> target;
    int width = 0, height = 0, hertz = 60;
    juce::String monitor;
    juce::Rectangle<int> bounds;
    bool visible = false;
};

OutputSurface::OutputSurface (std::unique_ptr<Pimpl> x) : p (std::move (x)) {}
OutputSurface::~OutputSurface() = default;
ID3D11RenderTargetView* OutputSurface::getTarget() const { return p->target.Get(); }
int OutputSurface::getWidth() const                      { return p->width; }
int OutputSurface::getHeight() const                     { return p->height; }
int OutputSurface::getHertz() const                      { return p->hertz; }

static const wchar_t* registerOutputClass()
{
    WNDCLASSEXW wc { sizeof (wc) };
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = windowProc;
    wc.hInstance = GetModuleHandleW (nullptr);
    wc.lpszClassName = L"DjingOutput";
    RegisterClassExW (&wc);
    return L"DjingOutput";
}

std::unique_ptr<OutputSurface> OutputSurface::open (ID3D11Device* device, const juce::String& name, const wchar_t* title)
{
    const auto monitors = MonitorInfo::all();
    const auto* m = findMonitor (monitors, name);
    if (m == nullptr)
        return nullptr;
    auto x = std::make_unique<Pimpl>();
    const auto b = m->bounds;
    x->monitor = name;
    x->bounds = b;
    if (const int hz = MonitorInfo::currentMode (name).hertz; hz > 1) x->hertz = hz;
    x->width = b.getWidth();
    x->height = b.getHeight();
    x->window = CreateWindowExW (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, registerOutputClass(), title, WS_POPUP,
                                 b.getX(), b.getY(), b.getWidth(), b.getHeight(), nullptr, nullptr, GetModuleHandleW (nullptr), &x->state);
    ComPtr<IDXGIDevice1> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<ID3D11Texture2D> buffer;
    DXGI_SWAP_CHAIN_DESC1 d {};
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (x->window == nullptr || FAILED (device->QueryInterface (IID_PPV_ARGS (&dxgi))) || FAILED (dxgi->GetAdapter (&adapter)) || FAILED (adapter->GetParent (IID_PPV_ARGS (&factory)))
        || FAILED (factory->CreateSwapChainForHwnd (device, x->window, &d, nullptr, nullptr, &x->chain))
        || FAILED (x->chain->GetBuffer (0, IID_PPV_ARGS (&buffer))) || FAILED (device->CreateRenderTargetView (buffer.Get(), nullptr, &x->target)))
        return nullptr;
    dxgi->SetMaximumFrameLatency (1);
    factory->MakeWindowAssociation (x->window, DXGI_MWA_NO_ALT_ENTER);
    return std::unique_ptr<OutputSurface> (new OutputSurface (std::move (x)));
}

OutputSurface::State OutputSurface::pump()
{
    for (MSG m; PeekMessageW (&m, nullptr, 0, 0, PM_REMOVE);)
    {
        TranslateMessage (&m);
        DispatchMessageW (&m);
    }
    // Änderungen an anderen Bildschirmen betreffen dieses Fenster nicht.
    if (p->state.displayChanged)
    {
        const auto monitors = MonitorInfo::all();
        const auto* m = findMonitor (monitors, p->monitor);
        p->state.displayChanged = m == nullptr || m->bounds != p->bounds;
        if (const int hz = MonitorInfo::currentMode (p->monitor).hertz; hz > 1) p->hertz = hz;
    }
    return p->state.closeRequested ? State::closed : p->state.displayChanged ? State::lost : State::ok;
}

bool OutputSurface::present (bool wait)
{
    const auto result = wait ? p->chain->Present (1, 0) : p->chain->Present (0, DXGI_PRESENT_DO_NOT_WAIT);
    if (result == DXGI_ERROR_WAS_STILL_DRAWING)
        return true;                                    // dieser Bildschirm lässt das Bild aus
    if (FAILED (result))
        return false;
    if (! std::exchange (p->visible, true))
        ShowWindow (p->window, SW_SHOWNOACTIVATE);
    if (result == DXGI_STATUS_OCCLUDED && wait)
        Sleep (15);
    return true;
}

//==============================================================================
OutputWindow::OutputWindow() : Thread ("Djing Titelanzeige"), wakeEvent (CreateEventW (nullptr, FALSE, FALSE, nullptr)) {}

OutputWindow::~OutputWindow()
{
    alive.reset();
    close();
    CloseHandle (wakeEvent);
}

void OutputWindow::post (std::function<void()> f)
{
    juce::MessageManager::callAsync ([weak = std::weak_ptr<bool> (alive), f = std::move (f)] { if (weak.lock() != nullptr) f(); });
}

void OutputWindow::wake() { SetEvent (wakeEvent); }

void OutputWindow::open (const juce::String& name)
{
    close();
    monitor = name;
    startThread (Priority::normal);
}

void OutputWindow::close()
{
    signalThreadShouldExit();
    wake();
    stopThread (10000);
}

void OutputWindow::setLook (const OutputLook& l)
{
    { const juce::ScopedLock sl (lock); look = l; ++lookRevision; }
    wake();
}

void OutputWindow::setText (const OutputText& t)
{
    // Tiefe Kopie: Bilder dürfen nicht zwischen Threads geteilt werden.
    { const juce::ScopedLock sl (lock); text = t; text.cover = t.cover.createCopy(); ++textRevision; }
    wake();
}

void OutputWindow::run()
{
    const bool com = SUCCEEDED (CoInitializeEx (nullptr, COINIT_MULTITHREADED));
    SetThreadDpiAwarenessContext (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetThreadExecutionState (ES_CONTINUOUS | ES_DISPLAY_REQUIRED);      // kein Bildschirmschoner während der Anzeige

    const auto* windowClass = registerOutputClass();
    bool reportedMissing = false;
    while (! threadShouldExit())
    {
        const auto monitors = MonitorInfo::all();
        const auto* target = findMonitor (monitors, monitor);
        if (target == nullptr)
        {
            // Abgezogener Monitor: warten statt das Bild auf den Arbeitsbildschirm zu legen.
            if (! std::exchange (reportedMissing, true))
                post ([this] { if (onMessage) onMessage (T8 ("Bildschirm der Titelanzeige ist nicht angeschlossen – sie erscheint, sobald er da ist.")); });
            WaitForSingleObject (wakeEvent, 1000);
            continue;
        }
        reportedMissing = false;

        WindowState state;
        const auto b = target->bounds;
        const auto window = CreateWindowExW (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, windowClass, L"Djing Titelanzeige", WS_POPUP,
                                             b.getX(), b.getY(), b.getWidth(), b.getHeight(), nullptr, nullptr, GetModuleHandleW (nullptr), &state);
        const bool again = window != nullptr && runSession (window);
        if (window != nullptr)
            DestroyWindow (window);
        if (state.closeRequested)
        {
            post ([this] { if (onCloseRequest) onCloseRequest(); });
            break;
        }
        if (! again && ! threadShouldExit())
        {
            post ([this] { if (onMessage) onMessage ("Titelanzeige: Grafikausgabe ist nicht möglich."); if (onCloseRequest) onCloseRequest(); });
            break;
        }
    }
    SetThreadExecutionState (ES_CONTINUOUS);
    if (com) CoUninitialize();
}

/** true = Sitzung darf neu beginnen (Bildschirmwechsel, Grafikgerät verloren). */
bool OutputWindow::runSession (void* handle)
{
    const auto window = static_cast<HWND> (handle);
    auto& state = *reinterpret_cast<WindowState*> (GetWindowLongPtrW (window, GWLP_USERDATA));
    OutputRenderer renderer;
    ComPtr<IDXGIDevice> dxgi;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    ComPtr<IDXGISwapChain1> chain;
    DXGI_SWAP_CHAIN_DESC1 d {};
    d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.BufferCount = 2;
    d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    if (! renderer.isReady() || FAILED (renderer.getDevice()->QueryInterface (IID_PPV_ARGS (&dxgi))) || FAILED (dxgi->GetAdapter (&adapter))
        || FAILED (adapter->GetParent (IID_PPV_ARGS (&factory)))
        || FAILED (factory->CreateSwapChainForHwnd (renderer.getDevice(), window, &d, nullptr, nullptr, &chain)))
        return false;
    factory->MakeWindowAssociation (window, DXGI_MWA_NO_ALT_ENTER);

    std::uint32_t seenLook = 0, seenText = 0;
    double last = juce::Time::getMillisecondCounterHiRes();
    bool visible = false;
    while (! threadShouldExit())
    {
        for (MSG m; PeekMessageW (&m, nullptr, 0, 0, PM_REMOVE);)
        {
            TranslateMessage (&m);
            DispatchMessageW (&m);
        }
        if (state.closeRequested || state.displayChanged)
            return true;

        OutputLook newLook;
        OutputText newText;
        bool lookChanged = false, textChanged = false;
        {
            const juce::ScopedLock sl (lock);
            if ((lookChanged = seenLook != lookRevision)) { newLook = look; seenLook = lookRevision; }
            if ((textChanged = seenText != textRevision)) { newText = text; newText.cover = text.cover.createCopy(); seenText = textRevision; }
        }
        if (lookChanged) renderer.setLook (newLook);
        if (textChanged) renderer.setText (newText);
        if (const auto e = renderer.takeError(); e.isNotEmpty())
            post ([this, e] { if (onMessage) onMessage (e); });

        const double now = juce::Time::getMillisecondCounterHiRes();
        const bool redraw = renderer.advance (juce::jlimit (0.0, 0.1, (now - last) * 0.001));
        last = now;
        if (! redraw && ! renderer.hasVideo())
        {
            MsgWaitForMultipleObjects (1, &wakeEvent, FALSE, 1000, QS_ALLINPUT);
            last = juce::Time::getMillisecondCounterHiRes();
            continue;
        }

        // Bei Video gibt der Bildwechsel des Monitors den Takt vor.
        ComPtr<ID3D11Texture2D> buffer;
        if (FAILED (chain->GetBuffer (0, IID_PPV_ARGS (&buffer))) || ! renderer.draw (buffer.Get()))
            return true;
        buffer.Reset();
        const auto result = chain->Present (1, 0);
        if (FAILED (result))
            return true;
        if (! std::exchange (visible, true))
            ShowWindow (window, SW_SHOWNOACTIVATE);
        if (result == DXGI_STATUS_OCCLUDED)
            Sleep (20);
    }
    return true;
}
}
