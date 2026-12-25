#include "AudioAlign.h"
#include "AudioDecoder.h"
#include "Dsp.h"
#include <juce_dsp/juce_dsp.h>
#include <bit>
#include <map>
#include <numbers>

namespace dj
{
AudioSketch::Builder::Builder (double sr) : rate (sr), step (juce::jmax (1, (int) (sr / 5500.0)))
{
    for (auto& f : lowpass) f.set (dsp::Biquad::Type::lowpass, 2100.0, sr);
    sketch.lowRate = sr / step;
}

void AudioSketch::Builder::process (const float* l, const float* r, int n)
{
    for (int i = 0; i < n; ++i)
    {
        const float x = 0.5f * (l[i] + r[i]);
        peak = juce::jmax (peak, std::abs (x));
        float y = x;
        for (auto& f : lowpass) y = f.process (0, y);
        if (++since >= step)
        {
            since = 0;
            sketch.low.push_back (y);
        }
        if ((double) ++samples >= (double) (sketch.peaks.size() + 1) * rate / perSecond)
        {
            sketch.peaks.push_back ((std::uint8_t) juce::jlimit (0, 255, (int) (peak * 255.0f)));
            peak = 0.0f;
        }
    }
}

AudioSketch AudioSketch::read (const juce::File& file, const std::atomic<bool>& stop, juce::String& error)
{
    const auto decoder = AudioDecoder::openVideo (file, error);
    if (decoder == nullptr) return {};
    Builder builder (decoder->sampleRate());
    std::vector<float> l (16384), r (16384);
    for (int n; ! stop.load() && (n = decoder->read (l.data(), r.data(), (int) l.size())) > 0;)
        builder.process (l.data(), r.data(), n);
    return stop.load() ? AudioSketch() : builder.finish();
}

/** Fingerabdrücke nach dem Verfahren von Haitsma und Kalker: Vorzeichen der Energieunterschiede benachbarter Bänder über die Zeit.
    speed > 1 hört die Aufnahme schneller ab. from und to in Hundertstelsekunden der schnelleren Zeit. */
static std::vector<std::uint32_t> fingerprints (const AudioSketch& s, double speed, int from, int to)
{
    constexpr int order = 11, size = 1 << order, bands = 33;
    static const juce::dsp::FFT fft (order);
    const double rate = s.lowRate * speed;
    const int length = juce::jmin (size, (int) (0.32 * rate));
    std::vector<float> window ((size_t) length), scratch ((size_t) size * 2);
    for (int i = 0; i < length; ++i)
        window[(size_t) i] = (float) (0.5 - 0.5 * std::cos (2.0 * std::numbers::pi * i / length));
    std::array<int, (size_t) bands + 1> edges;
    for (int b = 0; b <= bands; ++b)
        edges[(size_t) b] = (int) std::lround (300.0 * std::pow (2000.0 / 300.0, (double) b / bands) / rate * size);

    juce::Random random (from + (int) s.low.size());
    std::array<float, (size_t) bands> before {};
    std::vector<std::uint32_t> prints;
    prints.reserve ((size_t) juce::jmax (0, to - from));
    for (int f = from - 1; f < to; ++f)
    {
        std::fill (scratch.begin(), scratch.end(), 0.0f);
        const auto start = std::llround (f * rate / AudioSketch::perSecond) - length / 2;       // Fenster um den Zeitpunkt herum
        for (int i = 0; i < length; ++i)
            if (const auto p = start + i; p >= 0 && p < (std::int64_t) s.low.size()) scratch[(size_t) i] = s.low[(size_t) p] * window[(size_t) i];
        fft.performFrequencyOnlyForwardTransform (scratch.data(), true);
        std::array<float, (size_t) bands> energy {};
        float total = 0.0f;
        for (size_t b = 0; b < (size_t) bands; ++b)
        {
            for (int k = edges[b]; k < juce::jmax (edges[b] + 1, edges[b + 1]); ++k) energy[b] += scratch[(size_t) k] * scratch[(size_t) k];
            total += energy[b];
        }
        std::uint32_t bits = 0;
        for (size_t b = 0; b + 1 < (size_t) bands; ++b)
            if (energy[b] - energy[b + 1] - (before[b] - before[b + 1]) > 0.0f) bits |= 1u << b;
        // Stille gleicht jeder anderen Stille; Zufall verhindert Scheintreffer.
        if (f >= from) prints.push_back (total > 0.02f ? bits : (std::uint32_t) random.nextInt());
        before = energy;
    }
    return prints;
}

namespace
{
constexpr int rate = AudioSketch::perSecond, windowLength = 8 * rate, hop = 2 * rate, thin = 4;
constexpr double worst = 0.36;              // Fehlerrate, ab der ein Fenster als nicht gefunden gilt; Zufall liegt bei 0,5
using Prints = std::vector<std::uint32_t>;
struct Hit { double error = 1.0; int shift = 0; };

/** Fehlerrate eines Songabschnitts bei festem Versatz. Außerhalb des Videos zählt als Zufall. */
double errorRate (const std::uint32_t* song, const Prints& video, int videoFrom, int length, int step)
{
    int wrong = 0, count = 0;
    for (int i = 0; i < length; i += step, ++count)
        wrong += videoFrom + i >= 0 && videoFrom + i < (int) video.size() ? std::popcount (song[i] ^ video[(size_t) (videoFrom + i)]) : 16;
    return wrong / (32.0 * juce::jmax (1, count));
}

/** Die drei besten Stellen eines Fensters im ganzen Video; shift = Video minus Song. */
std::array<Hit, 3> search (const std::uint32_t* window, int songFrom, const Prints& video)
{
    std::array<Hit, 3> best;
    for (int v = -windowLength / 2; v < (int) video.size() - windowLength / 2; ++v)
    {
        const double e = errorRate (window, video, v, windowLength, thin);
        if (e >= 0.42 || e >= best.back().error) continue;
        const int shift = v - songFrom;
        const auto near = std::find_if (best.begin(), best.end(), [shift] (auto& b) { return b.error < 1.0 && std::abs (b.shift - shift) < rate / 2; });
        if (near != best.end()) { if (e < near->error) *near = { e, shift }; }
        else                    best.back() = { e, shift };
        std::sort (best.begin(), best.end(), [] (auto& a, auto& b) { return a.error < b.error; });
    }
    return best;
}

/** Grobes Tempo des Videos gegenüber dem Song, 0 = nirgends gefunden. Prüft zwölf Stellen des Songs von 1,00 aus nach außen. */
double findSpeed (const AudioSketch& song, const Prints& video, const std::atomic<bool>& stop)
{
    double bestSpeed = 0.0, bestScore = 0.0;
    for (int n = 0; n <= 16 && ! stop.load(); ++n)
    {
        const double speed = 1.0 + (n % 2 == 0 ? -1 : 1) * ((n + 1) / 2) * 0.01;
        const int length = (int) (song.seconds() * speed * rate);
        double score = 0.0;
        int hits = 0;
        for (int w = 0; w < 12 && length > windowLength; ++w)
        {
            const int from = (int) ((length - windowLength) * (w + 0.5) / 12.0);
            const auto window = fingerprints (song, 1.0 / speed, from, from + windowLength);
            const auto hit = search (window.data(), from, video)[0];
            if (hit.error < worst) { ++hits; score += 0.5 - hit.error; }
        }
        if (hits >= 2 && score > bestScore) { bestScore = score; bestSpeed = speed; }
        else if (bestScore > 1.0) break;        // wird wieder schlechter
    }
    return bestSpeed;
}
}

//==============================================================================
Alignment alignAudio (const AudioSketch& songSketch, const AudioSketch& videoSketch, const std::atomic<bool>& stop)
{
    Alignment result;
    const int ns = (int) songSketch.peaks.size();
    if (ns < windowLength || (int) videoSketch.peaks.size() < windowLength) return result;
    double speed = findSpeed (songSketch, fingerprints (videoSketch, 1.0, 0, (int) videoSketch.peaks.size()), stop);
    if (speed <= 0.0 || stop.load()) return result;

    // 1. Je Fenster die besten Stellen im ganzen Video suchen. Wandert der Treffer gleichmäßig, stimmt das Tempo noch nicht ganz.
    const auto song = fingerprints (songSketch, 1.0, 0, ns);
    const int windows = (ns - windowLength) / hop + 1;
    Prints video;
    std::map<int, double> votes;                // Versatz -> Gewicht
    for (int pass = 0; pass < 4; ++pass)
    {
        video = fingerprints (videoSketch, speed, 0, (int) ((double) videoSketch.peaks.size() / speed));
        votes.clear();
        std::vector<std::pair<int, int>> path;
        for (int w = 0; w < windows; ++w)
        {
            if (stop.load()) return {};
            const auto best = search (song.data() + w * hop, w * hop, video);
            for (auto& [e, shift] : best)
                if (e < worst + 0.04) votes[shift] += 0.5 - e;
            if (best[0].error < worst) path.push_back ({ w * hop, best[0].shift });
        }
        // Median der Steigungen: Sprünge an eingefügten Szenen sind selten und fallen heraus.
        std::vector<double> slopes;
        const int distance = (pass == 0 ? 20 : 60) * rate;
        for (size_t i = 0; i < path.size(); ++i)
            for (size_t k = i + 1; k < path.size(); ++k)
                if (const int d = path[k].first - path[i].first; d >= distance && std::abs (path[k].second - path[i].second) < d * 0.012)
                    slopes.push_back ((double) (path[k].second - path[i].second) / d);
        if (slopes.size() < 5) { if (pass == 0) continue; break; }
        std::nth_element (slopes.begin(), slopes.begin() + (std::ptrdiff_t) (slopes.size() / 2), slopes.end());
        const double slope = slopes[slopes.size() / 2];
        if (std::abs (slope) < 0.00004) break;
        if (pass < 3) speed *= 1.0 + slope;
    }
    const int nv = (int) video.size();

    // 2. Ähnliche Versätze zusammenfassen, die häufigsten behalten
    std::vector<std::pair<double, int>> candidates;
    while (! votes.empty() && candidates.size() < 16)
    {
        const auto sum = [&] (int shift) { double x = 0.0; for (auto it = votes.lower_bound (shift - 3); it != votes.end() && it->first <= shift + 3; ++it) x += it->second; return x; };
        std::pair<double, int> top { 0.0, 0 };
        for (auto& [shift, weight] : votes)
            if (const double x = sum (shift); x > top.first || (juce::exactlyEqual (x, top.first) && weight > votes[top.second])) top = { x, shift };
        candidates.push_back (top);
        votes.erase (votes.lower_bound (top.second - 6), votes.upper_bound (top.second + 6));
    }
    if (candidates.empty()) return result;

    // 3. Weg durch den Song mit möglichst wenigen Sprüngen. Letzter Zustand = Stelle fehlt im Video.
    const size_t states = candidates.size() + 1;
    constexpr double jump = 0.9;
    std::vector<std::vector<double>> cost ((size_t) windows, std::vector<double> (states));
    std::vector<std::vector<int>> from ((size_t) windows, std::vector<int> (states));
    std::vector<double> total (states, 0.0);
    for (int w = 0; w < windows; ++w)
    {
        const auto previous = total;
        const auto cheapest = (int) (std::min_element (previous.begin(), previous.end()) - previous.begin());
        for (size_t s = 0; s < states; ++s)
        {
            const double e = cost[(size_t) w][s] = s + 1 == states ? worst : errorRate (song.data() + w * hop, video, w * hop + candidates[s].second, windowLength, 1);
            const bool stay = w == 0 || previous[s] <= previous[(size_t) cheapest] + jump;
            from[(size_t) w][s] = stay ? (int) s : cheapest;
            total[s] = (stay ? previous[s] : previous[(size_t) cheapest] + jump) + e;
        }
    }
    std::vector<int> path ((size_t) windows);
    path.back() = (int) (std::min_element (total.begin(), total.end()) - total.begin());
    for (int w = windows - 1; w > 0; --w) path[(size_t) w - 1] = from[(size_t) w][(size_t) path[(size_t) w]];

    // 4. Grenzen bildgenau suchen: dort, wo der Wechsel die wenigsten Fehler macht
    const int missing = (int) states - 1;
    int found = 0, last = -1, lastWindow = 0;
    for (int w = 0; w < windows; ++w)
    {
        const int s = path[(size_t) w];
        if (s == missing) continue;
        ++found;
        if (s == last) { lastWindow = w; continue; }
        const int shift = candidates[(size_t) s].second;
        double start = 0.0;
        if (last >= 0)
        {
            const int before = candidates[(size_t) last].second, a = lastWindow * hop + windowLength / 4, b = juce::jmin (ns, w * hop + windowLength * 3 / 4);
            const auto wrong = [&] (int i, int x) { return i + x >= 0 && i + x < nv ? std::popcount (song[(size_t) i] ^ video[(size_t) (i + x)]) : 16; };
            int sum = 0, least = 0, cut = a;
            for (int i = a; i < b; ++i)
            {
                sum += wrong (i, before) - wrong (i, shift);
                if (sum < least) { least = sum; cut = i + 1; }
            }
            start = (double) cut / rate;
        }
        result.parts.push_back ({ start, (start + (double) shift / rate) * speed });
        last = s;
        lastWindow = w;
    }
    result.speed = std::abs (speed - 1.0) < 0.0001 ? 1.0 : speed;
    result.matched = (double) found / windows;
    if (result.matched < 0.1) result.parts.clear();
    return result;
}
}
