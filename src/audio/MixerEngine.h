#pragma once
#include "Dsp.h"
#include "EffectsEngine.h"
#include "core/ControlRegistry.h"

namespace dj
{
/** Spitzenwert, den der Audio-Thread anhebt und die Anzeige abholt. */
struct PeakMeter
{
    void push (float v) noexcept { if (v > value.load (std::memory_order_relaxed)) value.store (v, std::memory_order_relaxed); }
    float take() noexcept        { return value.exchange (0.0f, std::memory_order_relaxed); }
    std::atomic<float> value { 0.0f };
};

/** Lineare Faktoren der Regler (getrennt, damit Tests und Anzeige dieselben Kurven nutzen). */
namespace curves
{
    float gain (double v);              // -1..1 -> -12..+12 dB
    float eq (double v);                // -1..1 -> stumm..0 dB..+6 dB
    float fader (double v);             // 0..1, quadratisch
    float master (double v);            // 0,8 = 0 dB
    float phones (double v);            // 0,7 = 0 dB
    struct Pair { float a, b; };
    Pair crossfader (double x, double curve);
    /** side: 0 = links (A), 1 = nicht am Crossfader, 2 = rechts (B) */
    inline float side (Pair p, double side) { return side < 0.5 ? p.a : side > 1.5 ? p.b : 1.0f; }
}

/** Ein Mixerkanal: Gain -> EQ -> Filter; danach folgen Effekte, Vorhören und Fader in der MixerEngine. */
class MixerChannel
{
public:
    MixerChannel (ControlRegistry&, int index);
    void prepare (double sampleRate);

    /** Verarbeitet in-place. Danach enthält l/r das Signal vor dem Fader, faderGain die Faderwerte. */
    void process (float* l, float* r, float* faderGain, float* cueGain, int n) noexcept;
    PeakMeter meter, controllerMeter;      // je ein Abnehmer: Bildschirm und Controller-LEDs

private:
    Control &gain, &high, &mid, &low, &killHigh, &killMid, &killLow, &filter, &fader, &cue;
    dsp::ThreeBand eq;
    dsp::Svf lowpass, highpass;
    dsp::Smoothed sGain, sHigh, sMid, sLow, sFilter, sFader, sCue;
    int filterCounter = 0;
};

/** Summiert die Kanäle zu Master-, Booth- und Kopfhörersignal. */
class MixerEngine
{
public:
    static constexpr int maxBlock = 128, numChannels = 4;

    explicit MixerEngine (ControlRegistry&);
    void prepare (double sampleRate);

    struct Stereo { float* l; float* r; };
    /** Danach enthalten decks die fertigen Kanalsignale vor dem Fader; External Mixing gibt genau diese aus. */
    void process (std::array<Stereo, numChannels> decks, const std::array<FxClock, numChannels>& clocks, Stereo master, Stereo booth, Stereo phones, int n) noexcept;

    std::array<std::unique_ptr<MixerChannel>, numChannels> channels;
    EffectsEngine effects;
    PeakMeter masterL, masterR;
    std::atomic<bool> clipped { false };
    std::atomic<bool> external { false };       // ein Hardware-Mixer mischt, Fader und Summe sind wirkungslos
    std::atomic<float> limiterGain { 1.0f };

private:
    Control &crossfader, &curve, &master, &boothLevel, &phonesLevel, &cueMix, &limiterOn, &ceiling;
    std::array<Control*, numChannels> sides;
    std::array<dsp::Smoothed, numChannels> sCross;
    dsp::Smoothed sMaster, sBooth, sPhones, sCueMix;
    dsp::Limiter limiter, boothLimiter;
    std::array<std::array<float, dsp::Limiter::lookahead>, 2> cueDelay {};
    int cueDelayPos = 0;
};
}
