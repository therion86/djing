#pragma once
#include <juce_events/juce_events.h>
#include "OutputRenderer.h"
#include "ProjectionMapping.h"

struct ID3D11RenderTargetView;

namespace dj
{
struct MonitorInfo
{
    juce::String name;                  // Gerätename von Windows, z. B. "\\.\DISPLAY2"
    juce::Rectangle<int> bounds;        // Pixel
    bool primary = false;
    juce::String description() const;
    static std::vector<MonitorInfo> all();

    /** Bildmodi, die Monitor und Treiber anbieten, größte zuerst. */
    static std::vector<DisplayMode> modes (const juce::String& monitor);
    static DisplayMode currentMode (const juce::String& monitor);
    /** Stellt um, bis das Programm endet oder der Standardmodus zurückgegeben wird. Die Windows-Einstellung selbst bleibt unberührt. */
    static bool setMode (const juce::String& monitor, const DisplayMode&);
};

/** Rahmenloses Vollbildfenster samt Swapchain für ein vorhandenes Grafikgerät. Alles auf dem Thread des Aufrufers. */
class OutputSurface
{
public:
    /** nullptr = Monitor fehlt oder Grafikausgabe nicht möglich. */
    static std::unique_ptr<OutputSurface> open (ID3D11Device*, const juce::String& monitor, const wchar_t* title);
    ~OutputSurface();
    enum class State { ok, lost, closed };          // lost: Bildschirm hat gewechselt, neu öffnen; closed: Doppelklick
    State pump();
    ID3D11RenderTargetView* getTarget() const;
    int getWidth() const;
    int getHeight() const;
    int getHertz() const;
    /** wait: auf den Bildwechsel des Monitors warten. false = Fenster oder Gerät verloren. */
    bool present (bool wait = true);
private:
    struct Pimpl;
    explicit OutputSurface (std::unique_ptr<Pimpl>);
    std::unique_ptr<Pimpl> p;
};

/**
    Rahmenloses Vollbildfenster auf einem Monitor. Fenster, Video und Zeichnen laufen auf einem eigenen
    Thread; die Oberfläche übergibt nur Zustände. Nimmt nie den Tastaturfokus. Doppelklick schließt.
*/
class OutputWindow : private juce::Thread
{
public:
    OutputWindow();
    ~OutputWindow() override;

    void open (const juce::String& monitor);
    void close();
    bool isOpen() const { return isThreadRunning(); }
    void setLook (const OutputLook&);
    void setText (const OutputText&);

    /** Beide werden auf dem Message-Thread aufgerufen. */
    std::function<void (const juce::String&)> onMessage;
    std::function<void()> onCloseRequest;

private:
    void run() override;
    bool runSession (void* window);
    void post (std::function<void()>);
    void wake();

    juce::CriticalSection lock;
    juce::String monitor;
    OutputLook look;
    OutputText text;
    std::uint32_t lookRevision = 1, textRevision = 1;
    void* const wakeEvent;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
};
}
