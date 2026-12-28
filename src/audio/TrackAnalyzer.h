#pragma once
#include <juce_dsp/juce_dsp.h>
#include "Dsp.h"

namespace dj
{
/** Schätzt Tempo, Beatgrid und Tonart während des Dekodierens. Nur Hintergrund-Threads. */
class TrackAnalyzer
{
public:
    struct Result
    {
        double bpm = 0.0;           // 0 = kein Tempo gefunden
        double firstBeat = 0.0;     // Sekunden
        double confidence = 0.0;    // 0..1
        int key = -1;
    };

    explicit TrackAnalyzer (double sampleRate);
    void process (const float* left, const float* right, int n);
    Result finish();

private:
    static constexpr int onsetOrder = 10, keyOrder = 13, numBands = 8;
    void onsetFrame();
    void keyFrame();
    void findTempo (Result&) const;
    static double driftingTempo (const std::vector<double>& pulse, double fps, double bpm, int& from, double& tempoThere);
    void findKey (Result&) const;

    const double sampleRate;
    const int hop, decimation;
    juce::dsp::FFT onsetFft { onsetOrder }, keyFft { keyOrder };
    std::vector<float> window, keyWindow, ring, keyRing, scratch;
    int ringPos = 0, sinceHop = 0, keyPos = 0, keySince = 0, decimateCount = 0;
    std::array<int, numBands + 1> bandEdges {};
    std::array<float, numBands> previous {};
    std::vector<float> onsets, lowOnsets;
    std::array<dsp::Biquad, 3> antiAlias;
    std::array<double, 12> chroma {};
    std::vector<int> pitchClassOfBin;
};
}
