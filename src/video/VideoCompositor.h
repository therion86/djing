#pragma once
#include "ClipPlayer.h"

namespace dj
{
/** Aussehen einer Ebene; Zählwerte entsprechen den Schalterstellungen der Controls. */
struct LayerLook
{
    float opacity = 1.0f, scale = 1.0f, x = 0.0f, y = 0.0f, rotation = 0.0f;                // Grad im Uhrzeigersinn; x/y: 1 = halbe Bildbreite/-höhe
    float brightness = 0.0f, contrast = 0.0f, saturation = 0.0f, hue = 0.0f;
    float amount = 0.5f, maskSize = 0.8f, maskSoft = 0.1f;
    int blend = 0, effect = 0, mask = 0;
    bool fill = true, maskInvert = false;
};

struct LayerInput
{
    ClipPlayer::Frame from, to;         // view == nullptr: durchsichtig
    float mix = 1.0f;                   // 0 = from, 1 = to
    int transition = 0;
    LayerLook look;
};

namespace videonames
{
    juce::StringArray blends(), effects(), masks(), transitions(), strobeRates(), autoswitch();
}

/** Mischt Ebenen auf der Grafikkarte zu einem Bild. Alle Aufrufe vom Render-Thread. */
class VideoCompositor
{
public:
    /** nullptr + Fehlertext, wenn die Grafikkarte nicht mitspielt. */
    static std::unique_ptr<VideoCompositor> create (std::shared_ptr<Gpu>, int width, int height, juce::String& error);
    /** Übersetzt die Shader vorab, damit das Einschalten später nicht eine halbe Sekunde dauert. */
    static void warmUp();
    ~VideoCompositor();

    void begin();
    void add (const LayerInput&, double beat);
    /** Bild der bisherigen Ebenen, z. B. um Text darauf zu zeichnen. */
    ID3D11Texture2D* getCanvas() const;
    /** Letzter Schritt: Helligkeit 0..1 (Master, Blackout) und Blitz 0..1. */
    void finish (float level, float flash);
    ID3D11Texture2D* getResult() const;
    ID3D11ShaderResourceView* getResultView() const;
    /** Zeigt das Ergebnis in einem Ziel beliebiger Größe, Seitenverhältnis bleibt erhalten. */
    void show (ID3D11RenderTargetView*, int width, int height);

    int getWidth() const;
    int getHeight() const;

private:
    struct Pimpl;
    explicit VideoCompositor (std::unique_ptr<Pimpl>);
    std::unique_ptr<Pimpl> p;
};

/** Holt verkleinerte Bilder aus der Grafikkarte, ohne auf sie zu warten. */
class ImageReader
{
public:
    ImageReader (std::shared_ptr<Gpu>, int width, int height);
    /** Stößt eine Kopie an; false = die vorige ist noch nicht abgeholt. */
    bool request (VideoCompositor&);
    /** Für eigene Zeichnungen: Ziel füllen, dann finish(). */
    ID3D11RenderTargetView* getTarget() const { return pending ? nullptr : view.Get(); }
    void finish();
    /** Leeres Bild = noch nicht fertig. */
    juce::Image poll (bool wait = false);
private:
    std::shared_ptr<Gpu> gpu;
    const int width, height;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> target, staging;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> view;
    bool pending = false;
};
}
