#pragma once
#include "Mapping.h"

namespace dj
{
/** Gerätebeschreibung aus JSON. HID-Profile beschreiben Elemente und LEDs, MIDI-Profile nur Namen und Vorbelegung. */
struct ControllerProfile
{
    struct Input
    {
        juce::String id, name;
        enum class Kind { button, knob, selector, encoder, wheel };
        Kind kind = Kind::knob;
        int report = 0;                         // 0 = inputReport des Profils
        int offset = 0, mask = 0;               // offset zählt ab der Berichtsnummer; mask > 0: Taste, sonst 16-Bit-Regler
        int shift = 0;                          // selector und encoder: unterstes Bit; Schalter hat 2, Drehgeber 4 Bit
        double steps = 1.0;                     // encoder: Schritte je Raste, wheel (32-Bit-Zähler): Schritte je Zählerstand
        bool touch = false;                     // Berührung, zählt beim Anlernen nicht als Bedienung
        double min = 0.0, max = 4095.0;
        bool centre = false;                    // Mittenrastung
        int calibrationReport = 0, calibrationOffset = 0;
    };
    struct Output
    {
        int report = 0;                         // 0 = outputReport des Profils
        int offset = 0;
        juce::String element;                   // LED zeigt den Zustand der Funktion auf diesem Element
        bool shift = false, layered = false;    // layered: bei gehaltenem Shift die Shift-Ebene zeigen, falls belegt
        int meter = -1;                         // oder Pegel eines Kanals ab threshold dB
        double threshold = 0.0;
        int on = 127, off = 0;
    };

    /** Lichtpunkt am Rand eines Jogwheels, läuft mit dem Song um. */
    struct Ring { int report = 0, index = 0, positions = 2880; std::array<int, 2> colours {}; juce::String source; };   // Farbe für Deck A/B und C/D

    juce::String name, midiName, note;
    int vendor = 0, product = 0, inputReport = 0, outputReport = 0;
    std::vector<Input> inputs;
    std::vector<Output> outputs;
    std::vector<Ring> rings;
    std::vector<std::vector<std::uint8_t>> startReports;    // einmal beim Verbinden senden
    juce::var bindings;

    bool isHid() const { return vendor != 0; }
    const Input* find (const juce::String& id) const;
    std::vector<int> inputReports() const;
    static bool parse (const juce::String& json, ControllerProfile&, juce::String& error);
    /** Mitgelieferte Profile. */
    static std::vector<ControllerProfile> builtIn();
};

/** Übersetzt HID-Berichte in Signale; meldet nur Änderungen und unterdrückt Zittern der Regler. */
class HidDecoder
{
public:
    explicit HidDecoder (ControllerProfile& p) : profile (p), last (p.inputs.size(), -1), known (p.inputs.size(), false) {}
    void decode (const std::vector<std::uint8_t>& report, const std::function<void (const InputEvent&)>&);

private:
    ControllerProfile& profile;
    std::vector<int> last;
    std::vector<bool> known;                    // Zähler: erster Stand ist nur der Ausgangspunkt
};

/** Traktor Kontrol S4 MK3. */
ControllerProfile makeKontrolS4Mk3();
}
