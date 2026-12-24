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
        int offset = 0, mask = 0;               // mask > 0: Taste, sonst 16-Bit-Regler
        double min = 0.0, max = 4095.0;
        bool centre = false;                    // Mittenrastung
        int calibrationReport = 0, calibrationOffset = 0;
    };
    struct Output
    {
        int offset = 0;
        juce::String element;                   // LED zeigt den Zustand der Funktion auf diesem Element
        bool shift = false;
        int meter = -1;                         // oder Pegel eines Kanals ab threshold dB
        double threshold = 0.0;
        int on = 127, off = 0;
    };

    juce::String name, midiName, note;
    int vendor = 0, product = 0, inputReport = 0, outputReport = 0;
    std::vector<Input> inputs;
    std::vector<Output> outputs;
    juce::var bindings;

    bool isHid() const { return vendor != 0; }
    const Input* find (const juce::String& id) const;
    static bool parse (const juce::String& json, ControllerProfile&, juce::String& error);
    /** Mitgelieferte Profile. */
    static std::vector<ControllerProfile> builtIn();
};

/** Übersetzt HID-Berichte in Signale; meldet nur Änderungen und unterdrückt Zittern der Regler. */
class HidDecoder
{
public:
    explicit HidDecoder (ControllerProfile& p) : profile (p), last (p.inputs.size(), -1) {}
    void decode (const std::vector<std::uint8_t>& report, const std::function<void (const InputEvent&)>&);

private:
    ControllerProfile& profile;
    std::vector<int> last;
};
}
