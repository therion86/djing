#pragma once
#include <memory>
#pragma warning (push, 0)
#include <signalsmith-stretch.h>
#pragma warning (pop)

namespace dj
{
/** Tonhöhenkorrektur für Key Lock. Speicher wird nur in prepare() angefordert. */
class KeyLock
{
public:
    void prepare (double sampleRate)
    {
        stretch.presetDefault (2, (float) sampleRate, true);    // verteilt die Rechenlast über mehrere Blöcke
        latency = stretch.inputLatency() + stretch.outputLatency();
        stretch.reset();
        feed = 0.0;
        valid = 0;
        mix = 0.0f;
        mixStep = (float) (1.0 / (0.008 * sampleRate));
    }

    void process (float* const* in, float* const* out, int n, double tempo)
    {
        stretch.setTransposeFactor ((float) (1.0 / tempo));
        stretch.process (in, n, out, n);
        valid = std::min (valid + n, latency * 4);
    }

    int latency = 0, valid = 0;
    double feed = 0.0;              // Leseposition, dem Deck um die Latenz voraus
    float mix = 0.0f, mixStep = 1.0f;

private:
    signalsmith::stretch::SignalsmithStretch<float> stretch { 1 };
};
}
