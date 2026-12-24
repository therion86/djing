#include "MixerEngine.h"
#include "core/ControlCatalog.h"

namespace dj
{
namespace curves
{
    static float db (double v) { return (float) std::pow (10.0, v / 20.0); }
    float gain (double v)   { return db (12.0 * v); }
    float eq (double v)     { return v >= 0.0 ? db (6.0 * v) : (float) ((1.0 + v) * (1.0 + v)); }
    float fader (double v)  { return (float) (v * v); }
    float master (double v) { return (float) (v * v / 0.64); }
    float phones (double v) { return (float) (v * v / 0.49); }

    Pair crossfader (double x, double curve)
    {
        // curve 0: weich, leistungskonstant; 0,5: in der Mitte beide voll; 1: harter Cut (Scratch)
        const double k = std::pow (24.0, curve * curve), a = (1.0 - x) * 0.5, b = 1.0 - a;
        const auto shape = [k] (double t) { return (float) std::sin (0.5 * std::numbers::pi * std::min (1.0, t * k)); };
        return { shape (a), shape (b) };
    }
}

MixerChannel::MixerChannel (ControlRegistry& r, int i)
    : gain (r.get (channelId (i, "gain"))), high (r.get (channelId (i, "eq.high"))), mid (r.get (channelId (i, "eq.mid"))),
      low (r.get (channelId (i, "eq.low"))), killHigh (r.get (channelId (i, "kill.high"))), killMid (r.get (channelId (i, "kill.mid"))),
      killLow (r.get (channelId (i, "kill.low"))), filter (r.get (channelId (i, "filter"))), fader (r.get (channelId (i, "fader"))),
      cue (r.get (channelId (i, "cue"))) {}

void MixerChannel::prepare (double sr)
{
    eq.prepare (sr);
    lowpass.prepare (sr);
    highpass.prepare (sr);
    for (auto* s : { &sGain, &sHigh, &sMid, &sLow, &sFilter, &sFader, &sCue })
        s->prepare (sr, 5.0);
    filterCounter = 0;
}

void MixerChannel::process (float* l, float* r, float* faderGain, float* cueGain, int n) noexcept
{
    const float tGain = curves::gain (gain.get());
    const float tHigh = killHigh.isOn() ? 0.0f : curves::eq (high.get());
    const float tMid = killMid.isOn() ? 0.0f : curves::eq (mid.get());
    const float tLow = killLow.isOn() ? 0.0f : curves::eq (low.get());
    const float tFilter = (float) filter.get(), tFader = curves::fader (fader.get()), tCue = cue.isOn() ? 1.0f : 0.0f;

    for (int i = 0; i < n; ++i)
    {
        const float g = sGain.next (tGain), gh = sHigh.next (tHigh), gm = sMid.next (tMid), gl = sLow.next (tLow);
        const float f = sFilter.next (tFilter), amount = std::abs (f);

        if ((filterCounter++ & 15) == 0)
        {
            lowpass.setFrequency (20000.0 * std::pow (80.0 / 20000.0, (double) std::max (0.0f, -f)));
            highpass.setFrequency (20.0 * std::pow (8000.0 / 20.0, (double) std::max (0.0f, f)));
        }
        const float wet = juce::jlimit (0.0f, 1.0f, (amount - 0.01f) / 0.04f);

        float* const io[] { l + i, r + i };
        for (int ch = 0; ch < 2; ++ch)
        {
            const auto b = eq.split (ch, *io[ch] * g);
            const float x = b.low * gl + b.mid * gm + b.high * gh;
            const float lp = lowpass.process (ch, x).low, hp = highpass.process (ch, x).high;
            *io[ch] = x + wet * ((f < 0.0f ? lp : hp) - x);
        }
        faderGain[i] = sFader.next (tFader);
        cueGain[i] = sCue.next (tCue);
    }
}

MixerEngine::MixerEngine (ControlRegistry& r)
    : effects (r), crossfader (r.get ("mixer.crossfader")), curve (r.get ("mixer.crossfader.curve")), master (r.get ("mixer.master")),
      boothLevel (r.get ("mixer.booth")),      phonesLevel (r.get ("mixer.phones")), cueMix (r.get ("mixer.cuemix")), limiterOn (r.get ("mixer.limiter")),
      ceiling (r.get ("mixer.limiter.ceiling"))
{
    for (int i = 0; i < numChannels; ++i)
    {
        channels[(size_t) i] = std::make_unique<MixerChannel> (r, i);
        sides[(size_t) i] = &r.get (channelId (i, "xfader"));
    }
}

void MixerEngine::prepare (double sr)
{
    for (auto& c : channels)
        c->prepare (sr);
    effects.prepare (sr);
    for (auto& s : sCross)
        s.prepare (sr, 2.0);        // schnell genug für Cuts
    for (auto* s : { &sMaster, &sBooth, &sPhones, &sCueMix })
        s->prepare (sr, 10.0);
    limiter.prepare (sr);
    boothLimiter.prepare (sr);
    cueDelay = {};
    cueDelayPos = 0;
}

void MixerEngine::process (std::array<Stereo, numChannels> decks, const std::array<FxClock, numChannels>& clocks, Stereo out, Stereo booth, Stereo phones, int n) noexcept
{
    jassert (n <= maxBlock);
    float fader[numChannels][maxBlock], cueGain[numChannels][maxBlock];
    for (size_t c = 0; c < numChannels; ++c)
    {
        channels[c]->process (decks[c].l, decks[c].r, fader[c], cueGain[c], n);
        effects.process ((int) c, decks[c].l, decks[c].r, n, clocks[c]);
        float peak = 0.0f;
        for (int i = 0; i < n; ++i)
            peak = std::max ({ peak, std::abs (decks[c].l[i]), std::abs (decks[c].r[i]) });
        channels[c]->meter.push (peak);
        channels[c]->controllerMeter.push (peak);
    }

    const auto cross = curves::crossfader (crossfader.get(), curve.get());
    float tCross[numChannels];
    for (size_t c = 0; c < numChannels; ++c)
        tCross[c] = curves::side (cross, sides[c]->get());
    const float tMaster = curves::master (master.get()), tBooth = curves::master (boothLevel.get()), tPhones = curves::phones (phonesLevel.get()), tMix = (float) cueMix.get();
    const float limit = (float) std::pow (10.0, ceiling.get() / 20.0);
    const bool limiting = limiterOn.isOn();
    float peakL = 0.0f, peakR = 0.0f, lowestGain = 1.0f;

    for (int i = 0; i < n; ++i)
    {
        float l = 0.0f, r = 0.0f, cl = 0.0f, cr = 0.0f;
        for (size_t c = 0; c < numChannels; ++c)
        {
            const float g = fader[c][i] * sCross[c].next (tCross[c]);
            l += decks[c].l[i] * g;
            r += decks[c].r[i] * g;
            cl += decks[c].l[i] * cueGain[c][i];
            cr += decks[c].r[i] * cueGain[c][i];
        }

        // Booth hat eine eigene Lautstärke und hängt nicht am Master-Regler.
        const float bg = sBooth.next (tBooth);
        float bl = l * bg, br = r * bg;
        boothLimiter.process (bl, br, limit, limiting);
        booth.l[i] = juce::jlimit (-1.0f, 1.0f, bl);
        booth.r[i] = juce::jlimit (-1.0f, 1.0f, br);

        const float mg = sMaster.next (tMaster);
        l *= mg;
        r *= mg;
        limiter.process (l, r, limit, limiting);
        lowestGain = std::min (lowestGain, limiter.reduction);
        peakL = std::max (peakL, std::abs (l));
        peakR = std::max (peakR, std::abs (r));
        out.l[i] = juce::jlimit (-1.0f, 1.0f, l);
        out.r[i] = juce::jlimit (-1.0f, 1.0f, r);

        // Vorhören um dieselbe Zeit verzögern wie der Limiter, sonst laufen Cue und Master versetzt.
        const auto d = (size_t) cueDelayPos;
        const auto next = (d + 1) % (size_t) dsp::Limiter::lookahead;
        const float dl = cueDelay[0][next], dr = cueDelay[1][next];
        cueDelay[0][d] = cl;
        cueDelay[1][d] = cr;
        cueDelayPos = (int) next;

        const float mix = sCueMix.next (tMix), pg = sPhones.next (tPhones);
        phones.l[i] = juce::jlimit (-1.0f, 1.0f, (dl + mix * (out.l[i] - dl)) * pg);
        phones.r[i] = juce::jlimit (-1.0f, 1.0f, (dr + mix * (out.r[i] - dr)) * pg);
    }

    masterL.push (peakL);
    masterR.push (peakR);
    limiterGain.store (lowestGain, std::memory_order_relaxed);
    if (peakL > 1.0f || peakR > 1.0f)
        clipped.store (true, std::memory_order_relaxed);
}
}
