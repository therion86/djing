#pragma once
#include <juce_graphics/juce_graphics.h>
#include <memory>

struct ID3D11Device;
struct ID3D11Texture2D;

namespace dj
{
/** Aussehen der Titelanzeige. */
struct OutputLook
{
    juce::File background;              // Bild oder Video; leer = schwarz
    bool fill = true;                   // true = formatfüllend beschneiden, false = ganz zeigen
    double dim = 0.25;                  // Abdunkelung des Hintergrunds 0..0.9
    double textSize = 1.0;
    juce::Colour textColour { 0xffffffff };
    int vertical = 2, horizontal = 0;   // 0 oben/links, 1 Mitte, 2 unten/rechts
    bool cover = true, singleLine = false;
    bool operator== (const OutputLook&) const = default;
};

struct OutputText
{
    juce::String artist, title;
    juce::Image cover;
    bool isEmpty() const { return artist.isEmpty() && title.isEmpty(); }
};

bool isVideoFile (const juce::File&);      // siehe ClipPlayer

/** Zeichnet Hintergrund und Titel mit Direct3D/Direct2D. Alle Aufrufe vom selben Thread, COM als MTA initialisiert. */
class OutputRenderer
{
public:
    OutputRenderer();
    /** Teilt sich ein vorhandenes Gerät und zeichnet nur Text über ein Bild (Videoausgabe). */
    explicit OutputRenderer (ID3D11Device*);
    ~OutputRenderer();

    bool isReady() const;               // false = Grafikgerät nicht verfügbar
    ID3D11Device* getDevice() const;
    void setLook (const OutputLook&);
    void setText (const OutputText&);

    /** Holt das nächste Videobild und rechnet Überblendungen weiter. true = neu zeichnen. */
    bool advance (double seconds);
    bool hasVideo() const;
    /** Fehler seit dem letzten Aufruf, sonst leer. */
    juce::String takeError();

    /** false = Grafikgerät verloren, Renderer neu anlegen. */
    bool draw (ID3D11Texture2D* target);

    /** Nur der Text, der bisherige Inhalt bleibt stehen. */
    bool drawOver (ID3D11Texture2D* target);

    /** Rechnet ohne Fenster in ein Bild (Tests). */
    juce::Image renderToImage (int width, int height);

private:
    struct Pimpl;
    std::unique_ptr<Pimpl> p;
};
}
