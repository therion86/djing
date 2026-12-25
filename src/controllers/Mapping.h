#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <vector>
#include "core/ControlRegistry.h"

namespace dj
{
/** Signal eines Controllers, unabhängig von MIDI oder HID.
    source: "note:Kanal:Nummer", "cc:Kanal:Nummer", "cc14:Kanal:Nummer", "pitch:Kanal" oder der Elementname eines HID-Profils. */
struct InputEvent
{
    juce::String source;
    double value = 0.0;         // 0..1; Tasten 0 oder größer
    int raw = 0;                // MIDI-Rohwert, für relative Drehgeber
    bool button = false;
    bool relative = false;      // Drehgeber oder Jogwheel eines HID-Profils: Bewegung steht in steps
    double steps = 0.0;
};

enum class BindingMode { button, absolute, relative };
enum class ButtonAction { automatic, toggle, hold, set };       // automatic: Schalter schalten um, Taster gelten nur gehalten
enum class RelativeCode { twosComplement, signBit, offset64 };

/** Eine Zuordnung Signal -> Funktion. */
struct Binding
{
    juce::String source, target;
    BindingMode mode = BindingMode::absolute;
    bool shift = false;         // gilt nur bei gehaltener Shift-Taste
    bool invert = false;
    bool softTakeover = true;
    ButtonAction action = ButtonAction::automatic;
    double amount = 1.0;        // Zielwert (0..1) bei ButtonAction::set
    RelativeCode code = RelativeCode::twosComplement;
    double sensitivity = 1.0;
    bool feedback = true;       // LED bzw. Motorfader nachführen
    bool motor = false;
    int ledOn = 127, ledOff = 0;
    bool follow = false;        // Deck 1/2 wird zu Deck 3/4, solange die Seite des Controllers umgeschaltet ist
    juce::String when;          // gilt nur, solange diese Funktion den Wert "is" hat, z. B. Pad-Modi
    int is = 0;

    bool operator== (const Binding&) const = default;
    juce::var toVar() const;
    static Binding fromVar (const juce::var&);
};

using Bindings = std::vector<Binding>;
juce::var bindingsToVar (const Bindings&);
/** Unlesbare oder unbekannte Einträge werden ausgelassen und gezählt. */
Bindings bindingsFromVar (const juce::var&, const ControlRegistry&, int* skipped = nullptr);

/** Lesbarer Name, z. B. "CC 7 (Kanal 1)". */
juce::String describeSource (const juce::String& source);

/** Zerlegt MIDI in Signale. Ein Gerät, ein Thread. */
class MidiDecoder
{
public:
    /** Ruft f für jedes Signal auf; hochauflösende CCs zusätzlich als "cc14". */
    void decode (const std::uint8_t* data, int size, const std::function<void (const InputEvent&)>& f);

private:
    std::array<std::array<std::uint8_t, 32>, 16> msb {};
};

/** 0..max auf 0..1, wobei die MIDI-Mitte (64 bzw. 8192) genau 0,5 ergibt. */
double normaliseMidi (int value, int max);

/** Schritte eines relativen Drehgebers. */
int decodeRelative (int raw, RelativeCode);

/** Erkennt aus den Signalen einer Bewegung, um was für ein Bedienelement es sich handelt. */
class LearnDetector
{
public:
    void reset() { *this = LearnDetector(); }
    void feed (const InputEvent&, double ms);
    /** true, sobald result gültig ist. */
    bool finished (double ms);
    Binding result;

private:
    struct Entry { double value; int raw; bool button, relative; double ms; };
    std::vector<std::pair<juce::String, std::vector<Entry>>> seen;
    double last = 0.0;
};

/** Jogwheel-Ziele laufen nicht über einen Reglerwert, sondern direkt in das Deck. */
struct JogTarget
{
    virtual ~JogTarget() = default;
    virtual void jogMoved (int deck, double steps) = 0;
    virtual void jogTouched (int deck, bool) = 0;
};

/** Wendet Signale eines Geräts auf die Registry an. Nicht threadsicher; der Besitzer sperrt. */
class MappingEngine
{
public:
    MappingEngine (ControlRegistry&, JogTarget&);
    void setBindings (Bindings);
    const Bindings& getBindings() const { return bindings; }

    /** adopt: Reglerstellung ohne Soft Takeover übernehmen (Abgleich beim Verbinden). */
    void handle (const InputEvent&, bool adopt = false);
    /** Lässt alle gehaltenen Tasten los, z. B. beim Abziehen. */
    void releaseAll();
    bool isShift() const { return shiftControl.isOn(); }
    /** Zuordnung i gilt im aktuellen Pad-Modus. */
    bool isActive (size_t i) const;
    /** Funktion, die Zuordnung i gerade steuert (nach Deck-Umschaltung). */
    Control& getTarget (size_t i) const;

private:
    struct State { double last = -1.0, written = -1.0, pending = 0.0; bool engaged = false; Control* held = nullptr; };
    struct Target { Control *control = nullptr, *other = nullptr, *side = nullptr, *when = nullptr; };
    void press (const Binding&, State&, Control&);
    void release (const Binding&, State&);
    void absolute (const Binding&, State&, Control&, double value, bool adopt);
    void relative (const Binding&, State&, Control&, double steps);

    ControlRegistry& registry;
    JogTarget& jog;
    Control& shiftControl;
    Bindings bindings;
    std::vector<Target> targets;
    std::vector<State> states;
};
}
