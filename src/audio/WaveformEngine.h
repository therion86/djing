#pragma once
#include "Dsp.h"
#include "Track.h"

namespace dj
{
/** Berechnet beim Dekodieren Spitzenwerte je Frequenzband (Lade-Thread). */
class WaveformEngine
{
public:
    explicit WaveformEngine (Track& t) : track (t), framesPerBin (t.sampleRate / Track::binsPerSecond) { bands.prepare (t.sampleRate, 200.0, 2500.0); }

    void process (const float* l, const float* r, int n)
    {
        for (int i = 0; i < n; ++i)
        {
            const float mono = 0.5f * (l[i] + r[i]);
            const auto b = bands.split (0, mono);
            peak = std::max ({ peak, std::abs (l[i]), std::abs (r[i]) });
            low = std::max (low, std::abs (b.low));
            mid = std::max (mid, std::abs (b.mid));
            high = std::max (high, std::abs (b.high));
            if ((double) ++frame >= (double) (bin + 1) * framesPerBin)
                flush();
        }
    }

    void flush()
    {
        const auto toByte = [] (float v) { return (std::uint8_t) std::min (255.0f, v * 255.0f + 0.5f); };
        track.appendBin ({ toByte (peak), toByte (low), toByte (mid), toByte (high) });
        peak = low = mid = high = 0.0f;
        ++bin;
    }

private:
    Track& track;
    dsp::ThreeBand bands;
    const double framesPerBin;
    float peak = 0, low = 0, mid = 0, high = 0;
    std::int64_t frame = 0, bin = 0;
};
}
