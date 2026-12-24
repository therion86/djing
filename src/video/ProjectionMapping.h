#pragma once
#include <juce_graphics/juce_graphics.h>
#include <array>
#include <vector>

namespace dj
{
using MapPoint = juce::Point<float>;

/** Perspektivische Abbildung des Einheitsquadrats auf ein Viereck (oben links, oben rechts, unten rechts, unten links). */
class Homography
{
public:
    Homography() = default;
    explicit Homography (const std::array<MapPoint, 4>& corners);
    /** x/w, y/w ist der Zielpunkt; w braucht die Grafikkarte für die Perspektive. */
    struct Projected { float x, y, w; };
    Projected project (MapPoint) const noexcept;
    MapPoint map (MapPoint p) const noexcept { const auto q = project (p); return { q.x / q.w, q.y / q.w }; }
    MapPoint unmap (MapPoint) const noexcept;
private:
    std::array<double, 9> m { 1, 0, 0, 0, 1, 0, 0, 0, 1 };
};

/** Projektionsfläche: zeigt einen Ausschnitt des Videobilds an beliebiger Stelle eines Ausgangs. Koordinaten 0..1. */
struct MappingSlice
{
    static constexpr int maxCells = 8;
    juce::String name;
    bool enabled = true;
    juce::Rectangle<float> crop { 0.0f, 0.0f, 1.0f, 1.0f };                             // Ausschnitt des Videobilds
    int turns = 0;                                                                      // Vierteldrehungen des Inhalts
    bool flipX = false, flipY = false;
    std::array<MapPoint, 4> corners { MapPoint { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    float keystoneX = 0.0f, keystoneY = 0.0f;                                           // -1..1, wirkt zusätzlich zu den Ecken
    int columns = 1, rows = 1;                                                          // Felder des Warp-Gitters
    std::vector<MapPoint> grid;                                                         // (columns+1)*(rows+1) Punkte in der Fläche; leer = eben
    bool smooth = true;                                                                 // Kurven statt gerader Stücke
    std::array<float, 4> blend {};                                                      // weiche Kanten links, oben, rechts, unten (Anteil der Fläche)
    float gamma = 2.2f, brightness = 1.0f, red = 1.0f, green = 1.0f, blue = 1.0f;
    bool operator== (const MappingSlice&) const = default;

    /** Ecken einschließlich Keystone. */
    std::array<MapPoint, 4> effectiveCorners() const;
    void bakeKeystone() { corners = effectiveCorners(); keystoneX = keystoneY = 0.0f; }
    void setGridSize (int columns, int rows);                                           // behält die Form so gut wie möglich
    MapPoint& gridPoint (int column, int row) { return grid[(size_t) (row * (columns + 1) + column)]; }
    /** Verformung innerhalb der Fläche. */
    MapPoint warp (float u, float v) const noexcept;
    bool contains (MapPoint) const;
};

/** Vieleck auf einem Ausgang. Verdeckt sein Inneres oder lässt nur dieses frei. */
struct MappingMask
{
    juce::String name;
    bool enabled = true, showInside = false;
    float feather = 0.0f;                           // Anteil der Bildhöhe
    std::vector<MapPoint> points;
    bool operator== (const MappingMask&) const = default;
};

/** Gewünschter Bildmodus eines Monitors; 0 = wie in Windows eingestellt. */
struct DisplayMode
{
    int width = 0, height = 0, hertz = 0;
    bool isDefault() const { return width == 0; }
    bool operator== (const DisplayMode&) const = default;
};

struct MappingScreen
{
    juce::String monitor;                           // Gerätename von Windows; leer = automatisch
    bool enabled = true;
    DisplayMode mode;
    std::vector<MappingSlice> slices;               // leer = ganzes Bild, Seitenverhältnis bleibt
    std::vector<MappingMask> masks;
    bool operator== (const MappingScreen&) const = default;
};

struct Mapping
{
    static constexpr int maxScreens = 6, maxSlices = 32, maxMasks = 16, maxMaskPoints = 64;
    std::vector<MappingScreen> screens { MappingScreen {} };
    bool operator== (const Mapping&) const = default;
    juce::var toVar() const;
    /** Begrenzt alle Werte; unlesbare Teile entfallen. Es gibt immer mindestens einen Ausgang. */
    static Mapping fromVar (const juce::var&);
};

namespace mapping
{
    bool isConvex (const std::array<MapPoint, 4>&);
    /** Fläche, die das ganze Bild ohne Verzerrung zeigt. */
    MappingSlice fittedSlice (float canvasAspect, float screenAspect);
    /** Helligkeit einer weichen Kante. x: 0 außen, 1 innen. Zwei überlappende Kanten ergeben zusammen gleichmäßiges Licht. */
    float blendRamp (float x, float gamma) noexcept;
    /** Verteilt das Bild auf nebeneinander stehende Projektoren. overlap: Anteil eines Projektorbilds. */
    void spreadAcross (std::vector<MappingScreen>&, float overlap);
    juce::StringArray patternNames();
}
}
