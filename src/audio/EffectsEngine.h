#pragma once
#include <vector>
#include "Dsp.h"
#include "core/ControlRegistry.h"

namespace dj
{
/** Taktbezug eines Decks für tempo-synchrone Effekte. */
struct FxClock { double bpm = 120.0, beat = 0.0; bool running = false; };

/** Ein Effekt auf einem Deck. Alle acht Typen teilen sich denselben, vorab reservierten Speicher. */
class FxProcessor
{
public:
    struct Settings { int type = 0; bool on = false; float mix = 0.5f; std::array<float, 3> p {}; };

    void prepare (double sampleRate);
    void process (float* l, float* r, int n, const Settings&, const FxClock&) noexcept;

private:
    enum Type { delay, echo, reverb, flanger, phaser, filter, beatRepeat, gater };
    static bool hasTail (int type) { return type <= reverb; }
    void reset() noexcept;
    float readDelay (int ch, double samples) const noexcept;
    void write (int ch, float v) noexcept { line[(size_t) ch][(size_t) writePos] = v; }
    void advance() noexcept               { writePos = (writePos + 1) & mask; }

    void runDelay (float* wetL, float* wetR, const float* l, const float* r, int n, const Settings&, double beatSamples, float target) noexcept;
    void runReverb (float* wetL, float* wetR, const float* l, const float* r, int n, const Settings&, float target) noexcept;
    void runModulation (float* wetL, float* wetR, const float* l, const float* r, int n, const Settings&, const FxClock&, double beatsPerSample) noexcept;
    void runRepeat (float* wetL, float* wetR, const float* l, const float* r, int n, const Settings&, double beatSamples) noexcept;

    double sampleRate = 48000.0;
    int current = 0, writePos = 0, mask = 0;
    std::array<std::vector<float>, 2> line;             // Delay-Zeile, auch für Flanger und Beat Repeat
    std::array<std::array<std::vector<float>, 12>, 2> verb;
    std::array<std::array<int, 12>, 2> verbPos {};
    std::array<std::array<float, 8>, 2> verbDamp {};
    std::array<std::array<float, 6>, 2> phaserState {};
    std::array<float, 2> feedback {}, toneLow {}, toneHigh {};
    dsp::Svf svf;
    dsp::Smoothed amount, mix, delayTime, input, gate;
    double lfoBeat = 0.0;
    int recorded = 0, repeatPos = 0, quietSamples = 0;
    float switchGain = 1.0f;
    bool wasOn = false, idle = true;
};

/** Zwei Effekteinheiten, jede beliebigen Decks zuweisbar (in Reihe geschaltet). */
class EffectsEngine
{
public:
    static constexpr int numUnits = 2, numDecks = 4;
    explicit EffectsEngine (ControlRegistry&);
    void prepare (double sampleRate);
    void process (int deck, float* l, float* r, int n, const FxClock&) noexcept;

private:
    struct Unit
    {
        Control *type, *on, *mix;
        std::array<Control*, 3> params;
        std::array<Control*, numDecks> assign;
        std::array<FxProcessor, numDecks> processors;
    };
    std::array<Unit, numUnits> units;
};
}
