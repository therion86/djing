#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace dj::dsp
{
/** Exponentiell geglätteter Parameter gegen Knackser. */
struct Smoothed
{
    void prepare (double sampleRate, double ms) { coef = (float) (1.0 - std::exp (-1.0 / (sampleRate * ms * 0.001))); }
    float next (float target) noexcept
    {
        value += coef * (target - value);
        if (std::abs (target - value) < 1.0e-5f) value = target;
        return value;
    }
    float value = 0.0f, coef = 1.0f;
};

/** Stereo-Biquad (transponierte Direktform II). */
struct Biquad
{
    enum class Type { lowpass, highpass, allpass };

    void set (Type type, double freq, double sampleRate)
    {
        const double w = 2.0 * std::numbers::pi * std::min (freq, sampleRate * 0.45) / sampleRate;
        const double c = std::cos (w), alpha = std::sin (w) / std::numbers::sqrt2, a0 = 1.0 + alpha;    // Q = 0.7071
        a1 = -2.0 * c / a0;
        a2 = (1.0 - alpha) / a0;
        switch (type)
        {
            case Type::lowpass:  b1 = (1.0 - c) / a0;  b0 = b2 = b1 * 0.5; break;
            case Type::highpass: b1 = -(1.0 + c) / a0; b0 = b2 = b1 * -0.5; break;
            case Type::allpass:  b0 = a2; b1 = a1; b2 = 1.0; break;
        }
    }

    float process (int ch, float x) noexcept
    {
        auto& s = state[(size_t) ch];
        const double y = b0 * x + s[0];
        s[0] = b1 * x - a1 * y + s[1];
        s[1] = b2 * x - a2 * y;
        return (float) y;
    }

    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    std::array<std::array<double, 2>, 2> state {};
};

/** Dreiband-Isolator, Linkwitz-Riley 4. Ordnung. In Neutralstellung ist der Frequenzgang flach. */
class ThreeBand
{
public:
    struct Bands { float low, mid, high; };

    void prepare (double sr, double lowFreq = 250.0, double highFreq = 2500.0)
    {
        *this = {};
        using T = Biquad::Type;
        for (auto& f : lowLp)  f.set (T::lowpass, lowFreq, sr);
        for (auto& f : lowHp)  f.set (T::highpass, lowFreq, sr);
        for (auto& f : highLp) f.set (T::lowpass, highFreq, sr);
        for (auto& f : highHp) f.set (T::highpass, highFreq, sr);
        align.set (T::allpass, highFreq, sr);
    }

    Bands split (int ch, float x) noexcept
    {
        const float low  = align.process (ch, lowLp[1].process (ch, lowLp[0].process (ch, x)));
        const float rest = lowHp[1].process (ch, lowHp[0].process (ch, x));
        return { low, highLp[1].process (ch, highLp[0].process (ch, rest)), highHp[1].process (ch, highHp[0].process (ch, rest)) };
    }

private:
    std::array<Biquad, 2> lowLp, lowHp, highLp, highHp;
    Biquad align;
};

/** Zustandsvariables Filter; bleibt auch bei schnellen Frequenzänderungen stabil. */
class Svf
{
public:
    void prepare (double sr) { *this = {}; sampleRate = sr; }
    void setFrequency (double f) noexcept
    {
        const float g = (float) std::tan (std::numbers::pi * std::min (f, sampleRate * 0.45) / sampleRate);
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    struct Out { float low, high; };
    Out process (int ch, float x) noexcept
    {
        auto& s = state[(size_t) ch];
        const float v3 = x - s[1], v1 = a1 * s[0] + a2 * v3, v2 = s[1] + a2 * s[0] + a3 * v3;
        s[0] = 2.0f * v1 - s[0];
        s[1] = 2.0f * v2 - s[1];
        return { v2, x - k * v1 - v2 };
    }

private:
    static constexpr float k = 0.9f;    // 1/Q, leichte Resonanz
    double sampleRate = 48000.0;
    float a1 = 0, a2 = 0, a3 = 0;
    std::array<std::array<float, 2>, 2> state {};
};

/** Vorausschauender Peak-Limiter. Ausgang überschreitet die Schwelle nie. */
class Limiter
{
public:
    static constexpr int lookahead = 64;

    void prepare (double sampleRate)
    {
        *this = {};
        release = (float) (1.0 - std::exp (-1.0 / (sampleRate * 0.08)));
        gains.fill (1.0f);
        sum = lookahead;
    }

    void process (float& l, float& r, float ceiling, bool enabled) noexcept
    {
        const float peak = std::max (std::abs (l), std::abs (r));
        const float wanted = enabled && peak > ceiling ? ceiling / peak : 1.0f;

        // Gleitendes Minimum über das Vorausschau-Fenster (monotone Warteschlange).
        while (count > 0 && queue[(size_t) ((head + count - 1) % size)].gain >= wanted) --count;
        queue[(size_t) ((head + count++) % size)] = { wanted, time };
        if (time - queue[(size_t) head].time >= (unsigned) lookahead) { head = (head + 1) % size; --count; }
        const float minimum = queue[(size_t) head].gain;

        held = std::min (minimum, held + (1.0f - held) * release);

        // Mittelung über dasselbe Fenster ergibt einen weichen Einsatz ohne Überschwinger.
        const auto i = (size_t) (time % lookahead);
        sum += (double) held - gains[i];
        gains[i] = held;
        const float gain = std::min (1.0f, (float) (sum / lookahead));

        const float outL = delay[0][(i + 1) % lookahead], outR = delay[1][(i + 1) % lookahead];
        delay[0][i] = l;
        delay[1][i] = r;
        l = outL * gain;
        r = outR * gain;
        reduction = gain;
        ++time;
    }

    float reduction = 1.0f;

private:
    static constexpr int size = lookahead + 1;
    struct Entry { float gain; unsigned time; };
    std::array<Entry, size> queue {};
    std::array<float, lookahead> gains {};
    std::array<std::array<float, lookahead>, 2> delay {};
    double sum = lookahead;
    float release = 0.0f, held = 1.0f;
    int head = 0, count = 0;
    unsigned time = 0;
};

/** Gefensterte Sinc-Tabellen für die Abtastratenwandlung und spätere Pitch-Änderungen. */
class SincTables
{
public:
    static constexpr int taps = 32, phases = 512;
    using Table = std::array<std::array<float, taps>, phases + 1>;

    SincTables()
    {
        for (size_t t = 0; t < cutoffs.size(); ++t)
            for (int p = 0; p <= phases; ++p)
            {
                double sum = 0.0;
                std::array<double, taps> h {};
                for (int i = 0; i < taps; ++i)
                {
                    const double x = i - (taps / 2 - 1) - (double) p / phases, w = x / (taps / 2);
                    const double arg = std::numbers::pi * x * cutoffs[t];
                    const double sinc = std::abs (arg) < 1.0e-9 ? 1.0 : std::sin (arg) / arg;
                    h[(size_t) i] = std::abs (w) >= 1.0 ? 0.0 : sinc * bessel (8.0 * std::sqrt (1.0 - w * w));
                    sum += h[(size_t) i];
                }
                for (int i = 0; i < taps; ++i)
                    tables[t][(size_t) p][(size_t) i] = (float) (h[(size_t) i] / sum);
            }
    }

    /** ratio = Quell-Frames je Ausgabe-Frame. Oberhalb von 1 wird gegen Aliasing tiefer gefiltert. */
    const Table& forRatio (double ratio) const noexcept
    {
        for (size_t t = 0; t < cutoffs.size(); ++t)
            if (cutoffs[t] * ratio <= 1.05)
                return tables[t];
        return tables.back();
    }

private:
    static double bessel (double x)
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 30; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
        return sum;
    }

    static constexpr std::array<double, 7> cutoffs { 1.0, 0.92, 0.8, 0.65, 0.5, 0.35, 0.23 };
    std::array<Table, 7> tables {};
};
}
