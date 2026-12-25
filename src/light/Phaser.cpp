#include "Phaser.h"
#include "core/Text.h"
#include <cmath>
#include <set>

namespace dj::light
{
namespace
{
enum P { dimmer = 0, red = 2, green, blue, white, amber, uv, pan, tilt };
double wrap (double v) { return v - std::floor (v); }
double limited (const juce::var& v, double low, double high, double otherwise)
{
    const double d = v.isVoid() ? otherwise : (double) v;
    return std::isfinite (d) ? juce::jlimit (low, high, d) : otherwise;
}
}

std::vector<int> Phaser::parameters() const
{
    std::set<int> all;
    for (auto& s : steps)
        for (auto& [p, v] : s.values) all.insert (p);
    return { all.begin(), all.end() };
}

void Phaser::tidy()
{
    if (steps.size() > 32) steps.resize (32);
    beats = juce::jlimit (0.25, 128.0, beats);
    spread = juce::jlimit (0.0, 4.0, spread);
    groups = juce::jlimit (0, 64, groups);
    blocks = juce::jlimit (1, 64, blocks);
    wings = juce::jlimit (1, 16, wings);
    size = juce::jlimit (0.0, 1.0, size);
    for (const int p : parameters())
    {
        double last = 0.0;
        for (auto& s : steps) if (const auto v = s.values.find (p); v != s.values.end()) { last = v->second; break; }
        const double low = relative && (p == pan || p == tilt) ? -1.0 : 0.0;
        for (auto& s : steps)
        {
            auto& v = s.values.try_emplace (p, last).first->second;
            v = last = juce::jlimit (low, 1.0, v);
        }
    }
    for (auto& s : steps)
    {
        s.width = juce::jlimit (0.05, 16.0, s.width);
        s.transition = juce::jlimit (0.0, 1.0, s.transition);
    }
}

namespace
{
double totalWidth (const Phaser& p) { double w = 0.0; for (auto& s : p.steps) w += s.width; return w; }
/** Schmale Schritte dürfen nicht an die Untergrenze von tidy() stoßen, sonst verschieben sich alle anderen. */
void keepWidths (Phaser& p)
{
    double least = 1.0;
    for (auto& s : p.steps) least = juce::jmin (least, s.width);
    if (least < 0.05) for (auto& s : p.steps) s.width *= 0.05 / juce::jmax (1.0e-6, least);
}
constexpr double narrowest = 0.005;             // Anteil am Umlauf
}

Wave previewWave (const Phaser& p, int parameter)
{
    Wave w;
    w.curve = p.curve;
    w.beats = 1.0;
    w.drive = p.drive;
    const double total = juce::jmax (1.0e-6, totalWidth (p));
    double start = 0.0;
    for (auto& s : p.steps)
    {
        const auto v = s.values.find (parameter);
        w.starts.push_back (start);
        w.widths.push_back (s.width / total);
        w.transitions.push_back (s.transition);
        w.values.push_back (v != s.values.end() ? v->second : 0.0);
        start += s.width / total;
    }
    return w;
}

int insertStep (Phaser& p, double t)
{
    const int n = (int) p.steps.size();
    if (n == 0 || n >= 32) return -1;
    t = juce::jlimit (0.0, 1.0, t);
    PhaserStep added;
    const auto fillValues = [&] { for (const int q : p.parameters()) { const auto w = previewWave (p, q); added.values[q] = p.drive == Drive::beat ? w.at ({ juce::jmin (t, 0.999999) }) : w.atLevel (t, true); } };
    if (p.drive != Drive::beat)
    {
        fillValues();
        const int at = juce::jlimit (0, n, (int) (t * (n - 1)) + 1);
        added.width = p.steps[(size_t) juce::jmin (at, n - 1)].width;
        added.transition = p.steps[(size_t) juce::jmin (at, n - 1)].transition;
        p.steps.insert (p.steps.begin() + at, added);
        return at;
    }
    const double total = totalWidth (p);
    double start = 0.0;
    int k = 0;
    while (k < n - 1 && t > start + p.steps[(size_t) k].width / total) start += p.steps[(size_t) k++].width / total;
    const double length = p.steps[(size_t) k].width / total;
    if (length < 2.0 * narrowest) return -1;
    t = juce::jlimit (start + narrowest, start + length - narrowest, t);
    fillValues();
    auto& later = p.steps[(size_t) k];
    const double u = (t - start) / length, fade = later.transition;
    added.width = later.width * u;
    later.width *= 1.0 - u;
    if (fade > 0.0)                             // sonst springen beide wie bisher
    {
        added.transition = juce::jmin (1.0, fade / u);
        later.transition = fade > u ? (fade - u) / (1.0 - u) : 1.0;
    }
    else added.transition = 0.0;
    p.steps.insert (p.steps.begin() + k, added);
    keepWidths (p);
    return k;
}

void removeStep (Phaser& p, int step)
{
    const int n = (int) p.steps.size();
    if (n < 2 || step < 0 || step >= n) return;
    p.steps[(size_t) (step < n - 1 ? step + 1 : step - 1)].width += p.steps[(size_t) step].width;
    p.steps.erase (p.steps.begin() + step);
}

void moveStepEnd (Phaser& p, int step, double t)
{
    const int n = (int) p.steps.size();
    if (step < 0 || step >= n - 1) return;
    const double total = totalWidth (p);
    double start = 0.0;
    for (int i = 0; i < step; ++i) start += p.steps[(size_t) i].width / total;
    auto &a = p.steps[(size_t) step], &b = p.steps[(size_t) step + 1];
    const double both = (a.width + b.width) / total;
    if (both < 2.0 * narrowest) return;
    const double width = juce::jlimit (narrowest, both - narrowest, t - start);
    a.width = width * total;
    b.width = (both - width) * total;
    keepWidths (p);
}

const std::vector<Phaser>& phaserTemplates()
{
    static const auto all = []
    {
        std::vector<Phaser> list;
        const auto add = [&list] (const char* name, double beats, double spread, Curve curve, std::vector<PhaserStep> steps) -> Phaser&
        {
            Phaser p;
            p.name = T8 (name);
            p.beats = beats;
            p.spread = spread;
            p.curve = curve;
            p.steps = std::move (steps);
            return list.emplace_back (std::move (p));
        };
        const PhaserStep on { { { dimmer, 1.0 } }, 1.0, 0.0 }, off { { { dimmer, 0.0 } }, 1.0, 0.0 };
        const auto colour = [] (double r, double g, double b, double transition) { return PhaserStep { { { red, r }, { green, g }, { blue, b } }, 1.0, transition }; };
        // Dimmer
        add ("Lauflicht", 4, 1, Curve::linear, { on, off }).solo = true;
        { auto& p = add ("Hin und her", 8, 1, Curve::linear, { on, off }); p.solo = true; p.direction = Direction::bounce; }
        { auto& p = add ("Aus der Mitte", 2, 1, Curve::linear, { on, { { { dimmer, 0.0 } }, 2.0, 0.6 } }); p.wings = 2; p.direction = Direction::backward; }
        add ("Welle", 4, 1, Curve::soft, { { { { dimmer, 1.0 } } }, { { { dimmer, 0.0 } } } });
        add ("Atmen", 8, 0, Curve::soft, { { { { dimmer, 1.0 } } }, { { { dimmer, 0.15 } } } });
        add ("Beat-Puls", 1, 0, Curve::linear, { { { { dimmer, 1.0 } }, 0.15, 0.0 }, { { { dimmer, 0.1 } }, 0.85, 1.0 } });
        add ("Wechsel", 2, 1, Curve::linear, { on, off }).groups = 2;
        { auto& p = add ("Glitzern", 2, 1, Curve::linear, { { { { dimmer, 1.0 } }, 0.12, 0.0 }, { { { dimmer, 0.0 } }, 0.88, 0.3 } }); p.direction = Direction::random; }
        // Farbe
        add ("Regenbogen", 8, 1, Curve::linear, { colour (1, 0, 0, 1), colour (1, 1, 0, 1), colour (0, 1, 0, 1), colour (0, 1, 1, 1), colour (0, 0, 1, 1), colour (1, 0, 1, 1) });
        add ("Rot / Blau", 2, 1, Curve::linear, { colour (1, 0, 0, 0), colour (0, 0, 1, 0) }).groups = 2;
        add ("Farben im Takt", 16, 0, Curve::linear, { colour (1, 0, 0, 0), colour (0, 0, 1, 0), colour (0, 1, 0, 0), colour (1, 0, 1, 0) });
        { auto& p = add ("Feuer", 4, 1, Curve::soft, { colour (1, 0.05, 0, 1), colour (1, 0.45, 0, 1), colour (1, 0.15, 0, 1), colour (1, 0.6, 0.05, 1) }); p.direction = Direction::random; }
        // Bewegung um die aktuelle Position; acht Punkte je Umlauf
        const auto path = [] (auto&& x, auto&& y)
        {
            std::vector<PhaserStep> steps;
            for (int i = 0; i < 8; ++i) { const double a = i * juce::MathConstants<double>::pi / 4.0; steps.push_back ({ { { pan, x (a) }, { tilt, y (a) } } }); }
            return steps;
        };
        add ("Kreis", 8, 0, Curve::round, path ([] (double a) { return std::sin (a); }, [] (double a) { return std::cos (a); })).size = 0.1;
        add ("Acht", 8, 0, Curve::round, path ([] (double a) { return std::sin (a); }, [] (double a) { return 0.5 * std::sin (2.0 * a); })).size = 0.12;
        add ("Pan-Welle", 8, 1, Curve::soft, { { { { pan, 1.0 } } }, { { { pan, -1.0 } } } });
        add ("Tilt-Welle", 4, 1, Curve::soft, { { { { tilt, 1.0 } } }, { { { tilt, -1.0 } } } }).size = 0.1;
        // Nach Sound: erster Schritt leise, letzter laut. Die Plätze davor bleiben für eigene Phaser frei.
        list.resize (firstSoundPhaser);
        const auto sound = [&add] (const char* name, Drive drive, double spread, Curve curve, std::vector<PhaserStep> steps) { add (name, 4, spread, curve, std::move (steps)).drive = drive; };
        sound ("Bass-Puls", Drive::bass, 0, Curve::linear, { { { { dimmer, 0.05 } } }, { { { dimmer, 1.0 } } } });
        sound ("Pegelanzeige", Drive::total, 1, Curve::linear, { { { { dimmer, 0.0 } } }, { { { dimmer, 1.0 } } } });
        sound ("Höhen-Blitzen", Drive::highs, 0, Curve::linear, { { { { dimmer, 0.0 } } }, { { { dimmer, 1.0 } } } });
        sound ("Bass-Farbe", Drive::bass, 0, Curve::linear, { colour (0, 0, 1, 1), colour (1, 0, 1, 1), colour (1, 0, 0, 1) });
        for (auto& p : list) p.tidy();
        return list;
    }();
    return all;
}

//==============================================================================
double phaserOffset (const Phaser& p, int index, int count)
{
    const int blocks = juce::jmax (1, p.blocks);
    int n = juce::jmax (1, (count + blocks - 1) / blocks), i = juce::jlimit (0, n - 1, index / blocks);
    if (const int wings = juce::jmin (p.wings, n); wings > 1)
    {
        const int length = (n + wings - 1) / wings, wing = i / length;
        i %= length;
        if (wing % 2 == 1) i = juce::jmin (length, n - wing * length) - 1 - i;
        n = length;
    }
    if (p.direction == Direction::random)
    {
        // Feste Streuung, damit ein gespeicherter Effekt immer gleich aussieht
        auto h = (juce::uint32) (i + 1) * 2654435761u;
        h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
        return wrap (p.spread * (double) h / 4294967296.0);
    }
    if (p.groups > 0) { i %= p.groups; n = juce::jmin (n, p.groups); }
    return wrap (p.spread * i / n);
}

double Wave::atLevel (double level, bool strobe) const
{
    const size_t n = values.size();
    const double x = juce::jlimit (0.0, 1.0, (level - offset) / juce::jmax (0.01, span));
    if (n == 1) return values[0];
    // Ohne Freigabe darf ein einzelner Anstieg nicht über mehrere helle Schritte blitzen.
    const bool direct = ! strobe && flashes > 1;
    const double place = x * (double) (direct ? 1 : n - 1);
    const size_t k = juce::jmin (direct ? (size_t) 0 : n - 2, (size_t) place);
    const double from = values[k], to = direct ? values.back() : values[k + 1], t = transitions[direct ? n - 1 : k + 1], u = place - (double) k;
    double y = t <= 0.0 ? (u >= 0.5 ? 1.0 : 0.0) : juce::jlimit (0.0, 1.0, (u - 0.5) / t + 0.5);
    if (curve != Curve::linear) y = 0.5 - 0.5 * std::cos (y * juce::MathConstants<double>::pi);
    return from + (to - from) * y;
}

double Wave::at (const BeatNow& now) const
{
    const size_t n = values.size();
    if (n == 0) return 0.0;
    if (drive != Drive::beat) return atLevel (now.sound[(size_t) drive - 1], now.strobe);
    double length = juce::jmax (0.01, beats);
    if (! now.strobe && flashes > 0)
        while (now.bpm / 60.0 * flashes * (direction == Direction::bounce ? 2 : 1) / length > 3.0) length *= 2.0;
    double pos = wrap (now.beats / length);
    if (direction == Direction::bounce) pos = 0.999999 * (pos < 0.5 ? 2.0 * pos : 2.0 - 2.0 * pos);     // nie ganz 1, das wäre wieder die erste Lampe
    pos = wrap (direction == Direction::backward ? pos + offset : pos - offset);

    size_t k = n - 1;
    while (k > 0 && pos < starts[k]) --k;
    const double u = widths[k] > 0.0 ? (pos - starts[k]) / widths[k] : 1.0;
    if (transitions[k] <= 0.0 || u >= transitions[k]) return values[k];
    const double x = u / transitions[k], from = values[(k + n - 1) % n], to = values[k];
    if (curve == Curve::soft) return from + (to - from) * (0.5 - 0.5 * std::cos (x * juce::MathConstants<double>::pi));
    if (curve == Curve::round)
    {
        const double before = values[(k + 2 * n - 2) % n], after = values[(k + 1) % n];
        return 0.5 * (2.0 * from + (to - before) * x + (2.0 * before - 5.0 * from + 4.0 * to - after) * x * x + (3.0 * from - before - 3.0 * to + after) * x * x * x);
    }
    return from + (to - from) * x;
}

std::shared_ptr<const Wave> makeWave (const Fixture& f, int channel, const Phaser& p, const Fx& fx)
{
    if (f.mode == nullptr || p.isEmpty() || channel >= (int) f.values.size()) return nullptr;
    int parameter = -1;
    for (const int q : p.parameters())
        if (const auto c = channelsFor (f, q); std::find (c.begin(), c.end(), channel) != c.end()) { parameter = q; break; }
    if (parameter < 0) return nullptr;

    auto w = std::make_shared<Wave>();
    const bool position = parameter == pan || parameter == tilt;
    w->relative = p.relative && position;
    w->curve = p.curve;
    w->direction = p.direction;
    w->beats = p.beats;
    w->drive = p.drive;
    const bool mirrored = p.drive != Drive::beat && p.direction == Direction::backward;        // Pegel von der anderen Seite
    w->offset = phaserOffset (p, mirrored ? juce::jmax (0, fx.count - 1 - fx.index) : fx.index, fx.count);
    w->span = juce::jmin (1.0 - w->offset, 1.0 - 0.75 * juce::jmin (1.0, p.spread));
    auto probe = f;
    const auto rawOf = [&] (double v) -> double
    {
        setParameter (probe, parameter, v);
        if (channel < 0) return probe.virtualDimmer;
        const auto raw = probe.values[(size_t) channel];
        const auto& c = f.mode->channels[(size_t) channel];
        return isDimmerValue (c, raw) ? dimmerLevel (c, raw) : (double) raw;
    };
    bool jumps = false;
    if (channel >= 0)
    {
        (void) rawOf (1.0);
        const auto* fn = f.mode->channels[(size_t) channel].functionAt (probe.values[(size_t) channel]);
        jumps = fn == nullptr || ! fades (fn->attribute);
    }
    const double range = w->relative ? rawOf (1.0) - rawOf (0.0) : 0.0;

    // "Eine nach der anderen": Der erste Schritt dauert genau so lange wie der Abstand zur nächsten Lampe.
    double total = 0.0, first = p.steps[0].width;
    for (auto& s : p.steps) total += s.width;
    if (p.solo && p.drive == Drive::beat && p.steps.size() > 1)
    {
        const int blocks = juce::jmax (1, p.blocks), n = juce::jmax (1, (fx.count + blocks - 1) / blocks), wings = juce::jmax (1, juce::jmin (p.wings, n));
        const int places = juce::jmax (2, p.groups > 0 ? juce::jmin (p.groups, (n + wings - 1) / wings) : (n + wings - 1) / wings);
        const double rest = total - first;
        first = rest / (places - 1);
        total = rest + first;
    }
    double start = 0.0;
    for (size_t i = 0; i < p.steps.size(); ++i)
    {
        const auto& s = p.steps[i];
        const double width = (i == 0 ? first : s.width) / total;
        const auto v = s.values.find (parameter);
        const double value = v != s.values.end() ? v->second : 0.0;
        w->starts.push_back (start);
        w->widths.push_back (width);
        w->transitions.push_back (jumps ? 0.0 : s.transition);
        w->values.push_back (w->relative ? value * p.size * range : rawOf (value));
        start += width;
    }
    if (! position)
    {
        double low = w->values[0], high = low;
        for (const double v : w->values) { low = juce::jmin (low, v); high = juce::jmax (high, v); }
        for (size_t i = 0; i < w->values.size(); ++i)
            if (w->values[i] > w->values[(i + w->values.size() - 1) % w->values.size()] + 0.1 * (high - low)) ++w->flashes;
    }
    return w;
}

//==============================================================================
void Tempo::follow (double nowMs, double newBpm, const double* deckBeat)
{
    const std::scoped_lock l (lock);
    const double elapsed = juce::jlimit (0.0, 1.0, (nowMs - anchor) * 0.001);
    beat = beatAt (nowMs);
    anchor = nowMs;
    if (newBpm > 0.0) bpm = newBpm;
    if (deckBeat == nullptr) return;
    double error = *deckBeat - beat;
    // Beat 1 eines Vierertakts bleibt Beat 1, auch nach Sprüngen und Deckwechseln.
    error -= 4.0 * std::round (error / 4.0);
    beat += std::abs (error) > 0.1 ? error : error * juce::jmin (1.0, elapsed * 4.0);
}

void Tempo::align (double nowMs)
{
    const std::scoped_lock l (lock);
    beat = std::round (beatAt (nowMs));
    anchor = nowMs;
}

BeatNow Tempo::at (double nowMs) const
{
    const std::scoped_lock l (lock);
    const double factor = std::exp2 (std::round (speed.get()) - 2.0);
    BeatNow b { beatAt (nowMs) * factor, bpm * factor, strobe.isOn() };
    if (sound != nullptr) b.sound = sound (b.strobe);
    return b;
}

void Tempo::setSound (std::function<std::array<double, 4> (bool)> f)
{
    const std::scoped_lock l (lock);
    sound = std::move (f);
}

double Tempo::getBpm() const
{
    const std::scoped_lock l (lock);
    return bpm;
}

//==============================================================================
juce::var phaserToVar (const Phaser& p)
{
    auto* o = new juce::DynamicObject();
    const juce::var result (o);
    o->setProperty ("name", p.name);
    o->setProperty ("kurve", (int) p.curve);
    o->setProperty ("richtung", (int) p.direction);
    o->setProperty ("antrieb", (int) p.drive);
    o->setProperty ("beats", p.beats);
    o->setProperty ("verteilung", p.spread);
    o->setProperty ("gruppen", p.groups);
    o->setProperty ("bloecke", p.blocks);
    o->setProperty ("fluegel", p.wings);
    o->setProperty ("einzeln", p.solo);
    o->setProperty ("relativ", p.relative);
    o->setProperty ("groesse", p.size);
    juce::Array<juce::var> steps;
    for (auto& s : p.steps)
    {
        auto* q = new juce::DynamicObject();
        steps.add (juce::var (q));
        q->setProperty ("breite", s.width);
        q->setProperty ("uebergang", s.transition);
        auto* values = new juce::DynamicObject();
        q->setProperty ("werte", juce::var (values));
        for (auto& [i, v] : s.values) values->setProperty (lightParameters[(size_t) i].id, v);
    }
    o->setProperty ("schritte", steps);
    return result;
}

Phaser phaserFromVar (const juce::var& v)
{
    Phaser p;
    p.name = v["name"].toString();
    p.curve = (Curve) juce::jlimit (0, 2, (int) v["kurve"]);
    p.direction = (Direction) juce::jlimit (0, 3, (int) v["richtung"]);
    p.drive = (Drive) juce::jlimit (0, 4, (int) v["antrieb"]);
    p.beats = limited (v["beats"], 0.25, 128.0, 4.0);
    p.spread = limited (v["verteilung"], 0.0, 4.0, 1.0);
    p.groups = (int) v["gruppen"];
    p.blocks = (int) v["bloecke"];
    p.wings = (int) v["fluegel"];
    p.solo = v["einzeln"];
    p.relative = v["relativ"];
    p.size = limited (v["groesse"], 0.0, 1.0, 0.15);
    if (const auto* steps = v["schritte"].getArray())
        for (auto& s : *steps)
        {
            PhaserStep step;
            step.width = limited (s["breite"], 0.05, 16.0, 1.0);
            step.transition = limited (s["uebergang"], 0.0, 1.0, 1.0);
            for (size_t i = 0; i < lightParameters.size(); ++i)
                if (const auto value = s["werte"][lightParameters[i].id]; ! value.isVoid()) step.values[(int) i] = limited (value, -1.0, 1.0, 0.0);
            p.steps.push_back (std::move (step));
        }
    p.tidy();
    return p;
}
}
