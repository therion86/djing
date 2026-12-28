#include "TrackAnalyzer.h"
#include <numeric>

namespace dj
{
TrackAnalyzer::TrackAnalyzer (double sr)
    : sampleRate (sr), hop (juce::jmax (1, juce::roundToInt (sr / 172.0))), decimation (juce::jmax (1, (int) (sr / 11025.0)))
{
    const auto hann = [] (std::vector<float>& w, int size)
    {
        w.resize ((size_t) size);
        for (int i = 0; i < size; ++i)
            w[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / size));
    };
    hann (window, 1 << onsetOrder);
    hann (keyWindow, 1 << keyOrder);
    ring.resize (window.size());
    keyRing.resize (keyWindow.size());
    scratch.resize (keyWindow.size() * 2);

    const double edges[] { 0, 130, 250, 500, 1000, 2000, 4000, 8000, 16000 };
    for (size_t i = 0; i < bandEdges.size(); ++i)
        bandEdges[i] = juce::jlimit (i == 0 ? 1 : bandEdges[i - 1] + 1, (1 << onsetOrder) / 2 - numBands + (int) i,
                                     (int) std::lround (edges[i] / sr * (1 << onsetOrder)));

    for (auto& f : antiAlias)
        f.set (dsp::Biquad::Type::lowpass, 3000.0, sr);

    const double keyRate = sr / decimation;
    pitchClassOfBin.assign (keyWindow.size() / 2, -1);
    for (size_t b = 1; b < pitchClassOfBin.size(); ++b)
    {
        const double freq = (double) b * keyRate / (double) keyWindow.size();
        if (freq >= 60.0 && freq <= 2000.0)
        {
            const double note = 69.0 + 12.0 * std::log2 (freq / 440.0);
            if (std::abs (note - std::round (note)) < 0.3)
                pitchClassOfBin[b] = ((int) std::lround (note)) % 12;
        }
    }
}

void TrackAnalyzer::process (const float* l, const float* r, int n)
{
    for (int i = 0; i < n; ++i)
    {
        const float x = 0.5f * (l[i] + r[i]);
        ring[(size_t) ringPos] = x;
        ringPos = (ringPos + 1) & ((int) ring.size() - 1);
        if (++sinceHop >= hop)
        {
            sinceHop = 0;
            onsetFrame();
        }

        float y = x;
        for (auto& f : antiAlias)
            y = f.process (0, y);
        if (++decimateCount >= decimation)
        {
            decimateCount = 0;
            keyRing[(size_t) keyPos] = y;
            keyPos = (keyPos + 1) & ((int) keyRing.size() - 1);
            if (++keySince >= (int) keyRing.size() / 2)
            {
                keySince = 0;
                keyFrame();
            }
        }
    }
}

void TrackAnalyzer::onsetFrame()
{
    const int size = (int) ring.size();
    std::fill (scratch.begin(), scratch.begin() + size * 2, 0.0f);
    for (int i = 0; i < size; ++i)
        scratch[(size_t) i] = ring[(size_t) ((ringPos + i) & (size - 1))] * window[(size_t) i];
    onsetFft.performFrequencyOnlyForwardTransform (scratch.data(), true);

    float total = 0.0f;
    for (size_t b = 0; b < numBands; ++b)
    {
        float energy = 0.0f;
        for (int k = bandEdges[b]; k < bandEdges[b + 1]; ++k)
            energy += scratch[(size_t) k] * scratch[(size_t) k];
        const float level = std::log1p (100.0f * std::sqrt (energy) / (float) size);
        const float rise = juce::jmax (0.0f, level - previous[b]);
        previous[b] = level;
        total += rise;
        if (b == 0)
            lowOnsets.push_back (rise);
    }
    onsets.push_back (total);
}

void TrackAnalyzer::keyFrame()
{
    const int size = (int) keyRing.size();
    std::fill (scratch.begin(), scratch.end(), 0.0f);
    for (int i = 0; i < size; ++i)
        scratch[(size_t) i] = keyRing[(size_t) ((keyPos + i) & (size - 1))] * keyWindow[(size_t) i];
    keyFft.performFrequencyOnlyForwardTransform (scratch.data(), true);

    std::array<double, 12> frame {};
    double sum = 0.0;
    for (size_t b = 1; b + 1 < pitchClassOfBin.size(); ++b)
        if (const int pc = pitchClassOfBin[b]; pc >= 0 && scratch[b] > scratch[b - 1] && scratch[b] >= scratch[b + 1])     // nur Teiltöne, kein Rauschen
        {
            const double v = std::sqrt ((double) scratch[b]);
            frame[(size_t) pc] += v;
            sum += v;
        }
    if (sum > 1.0e-3)
        for (size_t i = 0; i < 12; ++i)
            chroma[i] += frame[i] / sum;
}

TrackAnalyzer::Result TrackAnalyzer::finish()
{
    Result r;
    findTempo (r);
    findKey (r);
    return r;
}

/** Tempo für Aufnahmen, die nicht nach Metronom gespielt sind. Abschnitte von 20 s werden einzeln gemessen;
    es gilt nur, wenn mindestens drei Viertel davon unabhängig dasselbe Tempo wie das ganze Stück ergeben. */
double TrackAnalyzer::driftingTempo (const std::vector<double>& pulse, double fps, double bpm, int& from, double& tempoThere)
{
    const int n = (int) pulse.size(), length = (int) (20.0 * fps);
    std::vector<double> tempi;
    int sections = 0;
    from = -1;
    for (int start = 0; start + length <= n; start += length)
    {
        const auto acf = [&] (int lag)
        {
            double s = 0.0;
            for (int i = start + lag; i < start + length; ++i) s += pulse[(size_t) i] * pulse[(size_t) (i - lag)];
            return s / (length - lag);
        };
        std::vector<double> known ((size_t) (fps * 60.0 / 65.0 * 4.0) + 3, -1.0);
        const auto at = [&] (double lag)
        {
            const auto i = (size_t) lag;
            for (auto k : { i, i + 1 }) if (known[k] < 0.0) known[k] = acf ((int) k);
            return known[i] + (lag - (double) i) * (known[i + 1] - known[i]);
        };
        const auto search = [&] (double low, double high, double step)
        {
            double best = 0.0, bestScore = 0.0;
            for (double b = low; b <= high; b += step)
            {
                const double lag = fps * 60.0 / b;
                if (const double s = at (lag) + at (2.0 * lag) + at (4.0 * lag); s > bestScore) { bestScore = s; best = b; }
            }
            return best;
        };
        ++sections;
        const double free = search (68.0, 185.0, 0.5);
        bool agrees = false;
        for (double ratio : { 0.5, 2.0 / 3.0, 0.75, 1.0, 4.0 / 3.0, 1.5, 2.0 })     // halbe, doppelte und punktierte Zählweise meinen dasselbe
            agrees = agrees || std::abs (free / (bpm * ratio) - 1.0) < 0.02;
        if (! agrees)
            continue;
        tempi.push_back (search (bpm * 0.97, bpm * 1.03, 0.05));
        if (from < 0) { from = start; tempoThere = tempi.back(); }
    }
    if (sections < 3 || (double) tempi.size() < 0.75 * sections)
        return 0.0;
    std::sort (tempi.begin(), tempi.end());
    const double middle = tempi[tempi.size() / 2];

    // Punktierte Rhythmen täuschen 4/3 oder 2/3 des Tempos vor. Dann wiederholt sich die Musik erst nach 16/3 statt nach 4 gezählten Schlägen.
    const double mean = std::accumulate (pulse.begin(), pulse.end(), 0.0) / n;
    const auto repeats = [&] (double beats)
    {
        const double lag = fps * 60.0 / middle * beats;
        double best = 0.0;
        for (int l = (int) (lag * 0.99); l <= (int) (lag * 1.01) + 1 && l < n; ++l)
        {
            double s = 0.0;
            for (int i = l; i < n; ++i) s += (pulse[(size_t) i] - mean) * (pulse[(size_t) (i - l)] - mean);
            best = juce::jmax (best, s / (n - l));
        }
        return best;
    };
    double factor = 1.0;
    if (repeats (16.0 / 3.0) > repeats (4.0))
        factor = std::abs (std::log2 (middle * 0.75 / 126.0)) < std::abs (std::log2 (middle * 1.5 / 126.0)) ? 0.75 : 1.5;
    tempoThere *= factor;
    return middle * factor;
}

void TrackAnalyzer::findTempo (Result& result) const
{
    const int n = (int) onsets.size();
    const double fps = sampleRate / hop;
    if (n < (int) (fps * 6.0))
        return;

    // Lokalen Mittelwert abziehen, damit laute Passagen nicht dominieren.
    const auto whiten = [n, fps] (const std::vector<float>& in)
    {
        const int half = (int) (fps * 0.5);
        std::vector<float> out ((size_t) n);
        double sum = 0.0;
        for (int i = 0; i < juce::jmin (n, half); ++i) sum += in[(size_t) i];
        for (int i = 0; i < n; ++i)
        {
            if (i + half < n) sum += in[(size_t) (i + half)];
            if (i - half - 1 >= 0) sum -= in[(size_t) (i - half - 1)];
            const int count = juce::jmin (n - 1, i + half) - juce::jmax (0, i - half) + 1;
            out[(size_t) i] = juce::jmax (0.0f, in[(size_t) i] - (float) (sum / count));
        }
        return out;
    };
    const auto all = whiten (onsets), low = whiten (lowOnsets);
    double energy = 0.0, lowEnergy = 0.0, total = 0.0;
    for (int i = 0; i < n; ++i) { energy += (double) all[(size_t) i] * all[(size_t) i]; lowEnergy += (double) low[(size_t) i] * low[(size_t) i]; total += all[(size_t) i]; }
    if (energy < 1.0e-6 * n)
        return;

    // 1. Grobes Tempo: Autokorrelation. Der Bass zählt stärker, sonst gelten Offbeat-Hi-Hats als eigener Beat.
    const double bassWeight = lowEnergy > 1.0e-6 * n ? std::sqrt (energy / lowEnergy) * 2.0 : 0.0;
    std::vector<double> pulse ((size_t) n);
    for (size_t i = 0; i < pulse.size(); ++i)
        pulse[i] = all[i] + bassWeight * low[i];
    const int maxLag = juce::jmin (n / 2, (int) (fps * 60.0 / 65.0 * 4.0) + 2);
    std::vector<double> acf ((size_t) maxLag + 1);
    for (int lag = 1; lag <= maxLag; ++lag)
    {
        double s = 0.0;
        for (int i = lag; i < n; ++i) s += pulse[(size_t) i] * pulse[(size_t) (i - lag)];
        acf[(size_t) lag] = s / (n - lag);
    }
    // Grundpegel abziehen, damit nur echte Wiederholung zählt.
    auto levels = acf;
    std::nth_element (levels.begin(), levels.begin() + (std::ptrdiff_t) levels.size() / 2, levels.end());
    const double floorLevel = levels[levels.size() / 2];
    const auto acfAt = [&] (double lag)
    {
        const int i = (int) lag;
        return i + 1 <= maxLag ? juce::jmax (0.0, acf[(size_t) i] + (lag - i) * (acf[(size_t) i + 1] - acf[(size_t) i]) - floorLevel) : 0.0;
    };
    double bestBpm = 0.0, bestScore = 0.0;
    for (double bpm = 68.0; bpm <= 185.0; bpm += 0.1)
    {
        const double lag = fps * 60.0 / bpm, octave = std::log2 (bpm / 126.0);
        const double beat = acfAt (lag), bar = acfAt (2 * lag) + acfAt (4 * lag);
        // Beat und Vielfache müssen beide stark sein, sonst gewinnen Tempi wie 2/3 des echten.
        const double score = beat * std::min (beat, 0.5 * bar) * std::exp (-0.5 * octave * octave / (0.45 * 0.45));
        if (score > bestScore) { bestScore = score; bestBpm = bpm; }
    }
    if (bestBpm <= 0.0)
        return;

    // 2. Feines Tempo: Bei konstantem Tempo addieren sich alle Beats des Stücks phasenrichtig.
    const auto spectrum = [&] (double bpm)
    {
        double sum = 0.0;
        for (int harmonic : { 1, 2, 4 })
        {
            const std::complex<double> step = std::polar (1.0, -2.0 * std::numbers::pi * harmonic * bpm / 60.0 / fps);
            std::complex<double> w (1.0, 0.0), acc;
            for (int i = 0; i < n; ++i)
            {
                acc += (double) all[(size_t) i] * w;
                w *= step;
            }
            sum += std::abs (acc);
        }
        return sum / total;
    };
    const double minutes = n / fps / 60.0, coarse = juce::jlimit (0.01, 0.2, 0.05 / minutes);
    const double from = bestBpm - 1.5, to = bestBpm + 1.5;
    double fine = bestBpm, fineScore = 0.0;
    for (double bpm = from; bpm <= to; bpm += coarse)
        if (const double s = spectrum (bpm); s > fineScore) { fineScore = s; fine = bpm; }
    for (double step = coarse * 0.5; step > 0.0005; step *= 0.5)
        for (const double candidate : { fine - step, fine + step })
            if (const double s = spectrum (candidate); s > fineScore) { fineScore = s; fine = candidate; }

    // Produktionen liegen meist auf ganzen BPM; nur übernehmen, wenn es praktisch gleich gut passt.
    if (const double whole = std::round (fine); std::abs (whole - fine) < 0.06 && spectrum (whole) > 0.97 * fineScore)
        fine = whole;

    result.confidence = juce::jlimit (0.0, 1.0, fineScore / 1.2);
    int foldStart = 0, foldEnd = n;
    double foldBpm = fine;
    if (result.confidence < 0.08)
    {
        // Von Hand gespielt: Das Grid passt am Anfang des ersten klaren Abschnitts und läuft danach langsam auseinander.
        fine = driftingTempo (pulse, fps, bestBpm, foldStart, foldBpm);
        if (fine <= 0.0)
            return;
        foldEnd = juce::jmin (n, foldStart + (int) (10.0 * fps));
    }

    // 3. Phase: Onsets auf einen Beat falten. Bass bevorzugen, sonst gewinnen Offbeat-Hi-Hats.
    const double beatFrames = fps * 60.0 / foldBpm;
    constexpr int bins = 240;
    std::array<double, bins> fold {};
    const double lowWeight = bassWeight;
    for (int i = foldStart; i < foldEnd; ++i)
    {
        const double phase = std::fmod ((i - foldStart) / beatFrames, 1.0) * bins, value = all[(size_t) i] + lowWeight * low[(size_t) i];
        const int b = (int) phase;
        const double frac = phase - b;
        fold[(size_t) (b % bins)] += value * (1.0 - frac);
        fold[(size_t) ((b + 1) % bins)] += value * frac;
    }
    const int width = juce::jmax (1, juce::roundToInt (bins / beatFrames));
    const auto smooth = [&] (int c)
    {
        double s = 0.0;
        for (int k = -2 * width; k <= 2 * width; ++k)
            s += fold[(size_t) ((c + k + bins * 4) % bins)] * std::exp (-0.5 * k * k / (double) (width * width));
        return s;
    };
    int peak = 0;
    for (int b = 1; b < bins; ++b)
        if (smooth (b) > smooth (peak)) peak = b;
    const double a = smooth (peak - 1), b0 = smooth (peak), c = smooth (peak + 1), denominator = a - 2.0 * b0 + c;
    const double refined = peak + (std::abs (denominator) > 1.0e-12 ? 0.5 * (a - c) / denominator : 0.0);

    // Ein Onset erscheint, wenn der Anschlag etwa 0,37 Fenster vor dessen Ende liegt (mit Testsignalen kalibriert).
    const double latency = 0.37 * (double) ring.size() / sampleRate - (double) hop / sampleRate;
    const double beatSeconds = 60.0 / foldBpm;
    double first = foldStart / fps + std::fmod (refined / bins * beatSeconds - latency + 4.0 * beatSeconds, beatSeconds);

    // Grid am ersten deutlich hörbaren Beat beginnen lassen; er gilt als Taktanfang.
    const auto strengthAt = [&] (double t)
    {
        double m = 0.0;
        const int centre = (int) ((t + latency) * fps);
        for (int i = centre - 3; i <= centre + 3; ++i)
            if (i >= 0 && i < n) m = juce::jmax (m, (double) all[(size_t) i] + lowWeight * low[(size_t) i]);
        return m;
    };
    std::vector<double> strengths;
    for (double t = first; t < foldEnd / fps; t += beatSeconds) strengths.push_back (strengthAt (t));
    auto sorted = strengths;
    std::nth_element (sorted.begin(), sorted.begin() + (std::ptrdiff_t) sorted.size() / 2, sorted.end());
    const double threshold = 0.5 * sorted[sorted.size() / 2];
    for (size_t i = 0; i < strengths.size(); ++i)
        if (strengths[i] > threshold) { first += (double) i * beatSeconds; break; }

    result.bpm = fine;
    result.firstBeat = first;
}

void TrackAnalyzer::findKey (Result& result) const
{
    double sum = 0.0;
    for (auto c : chroma) sum += c;
    if (sum <= 0.0)
        return;

    // Profile nach Krumhansl und Kessler
    static constexpr double major[] { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    static constexpr double minor[] { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
    double best = 0.0;
    for (int key = 0; key < 24; ++key)
    {
        const auto* profile = key < 12 ? major : minor;
        double mean = 0.0, meanC = sum / 12.0, xy = 0.0, xx = 0.0, yy = 0.0;
        for (int i = 0; i < 12; ++i) mean += profile[i] / 12.0;
        for (int i = 0; i < 12; ++i)
        {
            const double x = profile[i] - mean, y = chroma[(size_t) ((i + key) % 12)] - meanC;
            xy += x * y; xx += x * x; yy += y * y;
        }
        const double score = yy > 0.0 ? xy / std::sqrt (xx * yy) : 0.0;
        if (score > best) { best = score; result.key = key; }
    }
    if (best < 0.3)
        result.key = -1;
}
}
