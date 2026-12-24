#pragma once
#include <juce_core/juce_core.h>
#include <juce_graphics/juce_graphics.h>
#include <vector>

/** Frei angeordnete Lampen, Tasten und Bilder sowie Macros. Reine Daten. */
namespace dj::light
{
/** Feste Größe der Fläche; die Anzeige skaliert sie auf das Fenster. */
constexpr float layoutWidth = 1600.0f, layoutHeight = 900.0f, layoutGrid = 10.0f;
constexpr int maxLayoutItems = 1000, maxMacroSteps = 64;
/** Kürzere Pausen wären ein Stroboskop an der Sperre vorbei. */
constexpr double shortestWait = 0.2;

enum class ItemKind { lamp, control, image, text };

struct LayoutItem
{
    ItemKind kind = ItemKind::lamp;
    int lamp = 0;                               // Fixture::id
    juce::String control;                       // ID in der ControlRegistry
    juce::Rectangle<float> area { 0.0f, 0.0f, 90.0f, 100.0f };
    juce::String label;                         // leer = Name von Lampe oder Funktion
    juce::uint32 colour = 0;                    // ARGB, 0 = Standard
    juce::String image;                         // Dateiname im Ordner "bilder"
    bool operator== (const LayoutItem&) const = default;
};

struct Layout
{
    juce::String name;
    std::vector<LayoutItem> items;              // spätere liegen weiter vorn
    bool operator== (const Layout&) const = default;
};

struct MacroStep
{
    juce::String control;
    double value = 1.0;                         // Schalter: 0 aus, 1 ein, 2 umschalten; Tasten: ohne Bedeutung
    double wait = 0.0;                          // Sekunden Pause nach diesem Schritt
    bool operator== (const MacroStep&) const = default;
};

struct Macro
{
    juce::String name;
    std::vector<MacroStep> steps;
    bool isEmpty() const { return steps.empty(); }
    bool operator== (const Macro&) const = default;
};

/** Licht und Video, aber keine Strobe-Freigabe: Die bleibt eine Entscheidung von Hand. */
bool isLayoutControl (const juce::String& id);
/** Zusätzlich ohne Speichern, Flash und andere Macros. */
bool isMacroControl (const juce::String& id);

/** Größe und Lage begrenzen, damit nichts außerhalb der Fläche verschwindet. */
juce::Rectangle<float> keepInside (juce::Rectangle<float>);
double tidyWait (double seconds);
/** Erster freier Platz für ein Element dieser Größe, zeilenweise gesucht; Bilder zählen nicht als belegt. */
juce::Rectangle<float> freePlace (const Layout&, float width, float height);
enum class Arrangement { row, column, grid, circle };
void arrange (Layout&, const std::vector<int>& items, Arrangement);
/** Lampen im Rahmen, in der Richtung sortiert, in die er aufgezogen wurde. */
std::vector<int> lampsInside (const Layout&, juce::Point<float> from, juce::Point<float> to);

juce::var layoutToVar (const Layout&);
Layout layoutFromVar (const juce::var&);
juce::var macroToVar (const Macro&);
Macro macroFromVar (const juce::var&);
}
