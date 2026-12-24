#include "EffectsEngine.h"
#include "core/ControlCatalog.h"
#include "core/Musical.h"

namespace dj
{
static double beatsFor (float p) { return effectBeats[(size_t) juce::jlimit (0, (int) effectBeats.size() - 1, (int) (p * (float) effectBeats.size()))]; }

void FxProcessor::prepare (double sr)
{
    sampleRate = sr;
    const int size = juce::nextPowerOfTwo ((int) (sr * 5.0));
    mask = size - 1;
    for (auto& l : line)
        l.assign ((size_t) size, 0.0f);

    // Freeverb-Struktur: 8 Kamm- und 4 Allpassfilter je Kanal
    static constexpr int lengths[] { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617, 556, 441, 341, 225 };
    for (size_t ch = 0; ch < 2; ++ch)
        for (size_t i = 0; i < 12; ++i)
            verb[ch][i].assign ((size_t) ((lengths[i] + (int) ch * 23) * sr / 44100.0), 0.0f);

    amount.prepare (sr, 5.0);
    mix.prepare (sr, 10.0);
    input.prepare (sr, 5.0);
    gate.prepare (sr, 1.5);
    delayTime.prepare (sr, 60.0);
    reset();
}

void FxProcessor::reset() noexcept
{
    for (auto& l : line) std::fill (l.begin(), l.end(), 0.0f);
    for (auto& ch : verb) for (auto& v : ch) std::fill (v.begin(), v.end(), 0.0f);
    verbPos = {};
    verbDamp = {};
    phaserState = {};
    feedback = toneLow = toneHigh = {};
    svf.prepare (sampleRate);
    delayTime.value = input.value = amount.value = gate.value = 0.0f;
    writePos = recorded = repeatPos = quietSamples = 0;
    wasOn = false;
    idle = true;
}

float FxProcessor::readDelay (int ch, double samples) const noexcept
{
    const double pos = writePos - juce::jlimit (1.0, (double) mask - 1.0, samples);
    const auto base = (int) std::floor (pos);
    const float f = (float) (pos - base);
    const auto& l = line[(size_t) ch];
    const float a = l[(size_t) (base & mask)], b = l[(size_t) ((base + 1) & mask)];
    return a + f * (b - a);
}

void FxProcessor::runDelay (float* wl, float* wr, const float* l, const float* r, int n, const Settings& s, double beatSamples, float target) noexcept
{
    const bool pingPong = s.type == echo;
    double time = beatsFor (s.p[0]) * beatSamples;
    while (time > mask - 2) time *= 0.5;
    if (delayTime.value <= 0.0f)
        delayTime.value = (float) time;
    const float fb = s.p[1] * 0.95f;
    // TONE: Mitte neutral, links dumpfer, rechts dünner; Echo grundsätzlich etwas dunkler
    const float lowpass = (float) (1.0 - std::exp (-2.0 * std::numbers::pi * std::min (0.45 * sampleRate, (pingPong ? 6000.0 : 14000.0) * std::pow (0.05, std::max (0.0, 1.0 - 2.0 * s.p[2]))) / sampleRate));
    const float highpass = (float) (1.0 - std::exp (-2.0 * std::numbers::pi * (30.0 + 1500.0 * std::max (0.0f, 2.0f * s.p[2] - 1.0f)) / sampleRate));

    for (int i = 0; i < n; ++i)
    {
        const double d = delayTime.next ((float) time);
        const float in = input.next (target);
        float out[2];
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto c = (size_t) ch;
            toneLow[c] += lowpass * (readDelay (ch, d) - toneLow[c]);
            toneHigh[c] += highpass * (toneLow[c] - toneHigh[c]);
            out[ch] = toneLow[c] - toneHigh[c];
        }
        if (pingPong)
        {
            write (0, 0.5f * (l[i] + r[i]) * in + out[1] * fb);
            write (1, out[0] * juce::jmax (fb, 0.6f));
        }
        else
        {
            write (0, l[i] * in + out[0] * fb);
            write (1, r[i] * in + out[1] * fb);
        }
        advance();
        wl[i] = out[0];
        wr[i] = out[1];
    }
}

void FxProcessor::runReverb (float* wl, float* wr, const float* l, const float* r, int n, const Settings& s, float target) noexcept
{
    const float fb = 0.72f + 0.265f * s.p[0], damp = 0.05f + 0.75f * s.p[1];
    const float highpass = (float) (1.0 - std::exp (-2.0 * std::numbers::pi * 20.0 * std::pow (50.0, s.p[2]) / sampleRate));
    for (int i = 0; i < n; ++i)
    {
        const float x = (l[i] + r[i]) * 0.02f * input.next (target);
        for (size_t ch = 0; ch < 2; ++ch)
        {
            float sum = 0.0f;
            for (size_t c = 0; c < 8; ++c)
            {
                auto& buffer = verb[ch][c];
                auto& pos = verbPos[ch][c];
                const float y = buffer[(size_t) pos];
                verbDamp[ch][c] = y + damp * (verbDamp[ch][c] - y);
                buffer[(size_t) pos] = x + verbDamp[ch][c] * fb;
                if (++pos >= (int) buffer.size()) pos = 0;
                sum += y;
            }
            for (size_t a = 8; a < 12; ++a)
            {
                auto& buffer = verb[ch][a];
                auto& pos = verbPos[ch][a];
                const float y = buffer[(size_t) pos];
                buffer[(size_t) pos] = sum + y * 0.5f;
                sum = y - sum;
                if (++pos >= (int) buffer.size()) pos = 0;
            }
            toneHigh[ch] += highpass * (sum - toneHigh[ch]);
            (ch == 0 ? wl : wr)[i] = (sum - toneHigh[ch]) * 2.0f;
        }
    }
}

void FxProcessor::runModulation (float* wl, float* wr, const float* l, const float* r, int n, const Settings& s, const FxClock& clock, double beatsPerSample) noexcept
{
    // Langsame LFOs: RATE von 1/2 bis 16 Beats je Durchlauf
    const double period = std::exp2 (std::floor (4.99 - s.p[0] * 5.99) );
    if (clock.running)
        lfoBeat = clock.beat;
    for (int i = 0; i < n; ++i)
    {
        const double phase = lfoBeat / period;
        lfoBeat += beatsPerSample;
        const float in[] { l[i], r[i] };
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto c = (size_t) ch;
            const float lfo = (float) (0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * (phase + (s.type == filter ? 0.0 : 0.12 * ch))));
            float out = in[ch];
            if (s.type == flanger)
            {
                const double ms = 0.3 + (0.5 + 8.0 * s.p[1]) * lfo;
                const float d = readDelay (ch, ms * 0.001 * sampleRate);
                write (ch, in[ch] + d * s.p[2] * 0.9f);
                out = 0.7f * (in[ch] + d);
            }
            else if (s.type == phaser)
            {
                const double freq = 200.0 * std::pow (20.0, (double) (s.p[1] * lfo));
                const float t = (float) std::tan (std::numbers::pi * std::min (0.45, freq / sampleRate)), a = (t - 1.0f) / (t + 1.0f);
                float y = in[ch] + feedback[c] * s.p[2] * 0.8f;
                for (auto& z : phaserState[c])
                {
                    const float v = a * y + z;
                    z = y - a * v;
                    y = v;
                }
                feedback[c] = y;
                out = 0.7f * (in[ch] + y);
            }
            else
            {
                if (ch == 0 && (i & 7) == 0)
                    svf.setFrequency (juce::jlimit (40.0, 18000.0, 100.0 * std::pow (120.0, (double) s.p[1]) * std::pow (16.0, (double) (s.p[2] * (lfo * 2.0f - 1.0f)))));
                out = svf.process (ch, in[ch]).low;
            }
            (ch == 0 ? wl : wr)[i] = out;
        }
        if (s.type == flanger)
            advance();
    }
}

void FxProcessor::runRepeat (float* wl, float* wr, const float* l, const float* r, int n, const Settings& s, double beatSamples) noexcept
{
    if (s.on && ! wasOn)
        recorded = repeatPos = 0;
    static constexpr double sizes[] { 1.0, 0.75, 0.5, 0.25, 0.125, 0.0625, 0.03125 };
    const int wanted = juce::jlimit (32, mask, (int) (sizes[juce::jlimit (0, 6, (int) (s.p[0] * 7.0f))] * beatSamples));
    const float decay = 1.0f - 0.5f * s.p[1], open = 1.0f - 0.9f * s.p[2];
    const int fade = juce::jmax (1, (int) (0.0015 * sampleRate));

    for (int i = 0; i < n; ++i)
    {
        // Ein ganzer Beat wird mitgeschnitten, damit SIZE auch nachträglich größer werden kann.
        if (recorded < juce::jmin (mask, (int) beatSamples))
        {
            line[0][(size_t) recorded] = l[i];
            line[1][(size_t) recorded] = r[i];
            ++recorded;
        }
        const int length = juce::jmin (wanted, juce::jmax (32, recorded));
        const int pass = repeatPos / wanted, pos = repeatPos % wanted;
        if (pass == 0 || pos >= length)
        {
            wl[i] = l[i];
            wr[i] = r[i];
        }
        else
        {
            const int openLength = (int) (length * open);
            const float edge = juce::jlimit (0.0f, 1.0f, (float) juce::jmin (pos + 1, openLength - pos) / (float) fade);
            const float g = std::pow (decay, (float) pass) * edge;
            wl[i] = line[0][(size_t) pos] * g;
            wr[i] = line[1][(size_t) pos] * g;
        }
        ++repeatPos;
    }
}

void FxProcessor::process (float* l, float* r, int n, const Settings& wantedSettings, const FxClock& clock) noexcept
{
    auto s = wantedSettings;
    if (s.type != current)
    {
        // Typwechsel: erst ausblenden, dann umschalten.
        if (! idle && switchGain > 0.0f)
        {
            s.type = current;
        }
        else
        {
            current = s.type;
            reset();
        }
    }
    const bool switching = s.type != wantedSettings.type;
    if (idle && ! s.on)
    {
        wasOn = false;
        return;
    }
    if (idle)
        mix.value = s.mix;
    idle = false;

    constexpr int maxBlock = 128;
    jassert (n <= maxBlock);
    float wl[maxBlock], wr[maxBlock];
    const double bpm = clock.bpm > 20.0 ? clock.bpm : 120.0, beatSamples = sampleRate * 60.0 / bpm;
    const float target = s.on && ! switching ? 1.0f : 0.0f;

    switch (s.type)
    {
        case delay: case echo: runDelay (wl, wr, l, r, n, s, beatSamples, target); break;
        case reverb:           runReverb (wl, wr, l, r, n, s, target); break;
        case beatRepeat:       runRepeat (wl, wr, l, r, n, s, beatSamples); break;
        case gater:
        {
            const double length = effectBeats[(size_t) juce::jlimit (0, 4, 4 - (int) (s.p[0] * 5.0f))];
            if (clock.running) lfoBeat = clock.beat;
            gate.coef = (float) (1.0 - std::exp (-1.0 / (sampleRate * (0.001 + 0.03 * s.p[2]))));
            for (int i = 0; i < n; ++i)
            {
                const double phase = lfoBeat / length - std::floor (lfoBeat / length);
                lfoBeat += 1.0 / beatSamples;
                const float g = gate.next (phase < 0.1 + 0.8 * s.p[1] ? 1.0f : 0.0f);
                wl[i] = l[i] * g;
                wr[i] = r[i] * g;
            }
            break;
        }
        default: runModulation (wl, wr, l, r, n, s, clock, 1.0 / beatSamples); break;
    }
    wasOn = s.on;

    float loudest = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        const float m = mix.next (s.mix), a = amount.next (target);
        switchGain = juce::jlimit (0.0f, 1.0f, switchGain + (switching ? -0.005f : 0.005f));
        if (hasTail (s.type))
        {
            // Ausklingen nach dem Abschalten: Das Original bleibt voll, die Fahne läuft aus.
            const float dry = 1.0f - a * juce::jmax (0.0f, 2.0f * m - 1.0f), wet = juce::jmin (1.0f, 2.0f * m) * switchGain;
            loudest = juce::jmax (loudest, std::abs (wl[i]), std::abs (wr[i]));
            l[i] = l[i] * dry + wl[i] * wet;
            r[i] = r[i] * dry + wr[i] * wet;
        }
        else
        {
            l[i] += a * m * (wl[i] - l[i]);
            r[i] += a * m * (wr[i] - r[i]);
        }
    }

    // Nichts mehr zu hören: Rechenzeit sparen und Zustand leeren.
    quietSamples = ! s.on && loudest < 1.0e-5f && amount.value <= 0.0f ? quietSamples + n : 0;
    if (switching && switchGain <= 0.0f && amount.value < 0.001f)
        idle = true;
    else if (quietSamples > (hasTail (s.type) ? (int) (sampleRate * 4.5) : 0))
        reset();
}

EffectsEngine::EffectsEngine (ControlRegistry& r)
{
    for (int u = 0; u < numUnits; ++u)
    {
        auto& unit = units[(size_t) u];
        unit.type = &r.get (fxId (u, "type"));
        unit.on = &r.get (fxId (u, "on"));
        unit.mix = &r.get (fxId (u, "mix"));
        for (size_t p = 0; p < 3; ++p)
            unit.params[p] = &r.get (fxId (u, "param." + juce::String (p + 1)));
        for (size_t d = 0; d < numDecks; ++d)
            unit.assign[d] = &r.get (fxId (u, "deck." + juce::String (d + 1)));
    }
}

void EffectsEngine::prepare (double sr)
{
    for (auto& u : units)
        for (auto& p : u.processors)
            p.prepare (sr);
}

void EffectsEngine::process (int deck, float* l, float* r, int n, const FxClock& clock) noexcept
{
    for (auto& u : units)
    {
        FxProcessor::Settings s;
        s.type = (int) u.type->get();
        s.on = u.on->isOn() && u.assign[(size_t) deck]->isOn();
        s.mix = (float) u.mix->get();
        for (size_t p = 0; p < 3; ++p)
            s.p[p] = (float) u.params[p]->get();
        u.processors[(size_t) deck].process (l, r, n, s, clock);
    }
}
}
