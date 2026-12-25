#include "ControllerProfile.h"
#include "core/Text.h"

namespace dj
{
const ControllerProfile::Input* ControllerProfile::find (const juce::String& id) const
{
    for (auto& i : inputs) if (i.id == id) return &i;
    return nullptr;
}

std::vector<int> ControllerProfile::inputReports() const
{
    std::vector<int> list;
    for (auto& i : inputs)
        if (const int id = i.report != 0 ? i.report : inputReport; std::find (list.begin(), list.end(), id) == list.end()) list.push_back (id);
    return list;
}

bool ControllerProfile::parse (const juce::String& json, ControllerProfile& p, juce::String& error)
{
    juce::var v;
    if (const auto r = juce::JSON::parse (json, v); r.failed())
    {
        error = r.getErrorMessage();
        return false;
    }
    p = {};
    p.name = v["name"].toString();
    p.note = v["note"].toString();
    p.midiName = v["midi"].toString();
    p.bindings = v["bindings"];
    if (const auto hid = v["hid"]; hid.isObject())
    {
        p.vendor = hid["vendor"].toString().getHexValue32();
        p.product = hid["product"].toString().getHexValue32();
        p.inputReport = hid["inputReport"];
        p.outputReport = hid["outputReport"];
        if (const auto* list = hid["inputs"].getArray())
            for (auto& i : *list)
            {
                Input x;
                x.id = i["id"].toString();
                x.name = i["name"].toString();
                x.offset = i["offset"];
                x.mask = i["mask"];
                x.report = i["report"];
                x.shift = i["shift"];
                x.steps = i.getProperty ("steps", x.steps);
                x.touch = i["touch"];
                static const juce::StringArray kinds { "button", "knob", "selector", "encoder", "wheel" };
                const int kind = kinds.indexOf (i["kind"].toString());
                x.kind = kind >= 0 ? (Input::Kind) kind : x.mask != 0 ? Input::Kind::button : Input::Kind::knob;
                x.min = i.getProperty ("min", x.min);
                x.max = i.getProperty ("max", x.max);
                x.centre = i["centre"];
                x.calibrationReport = i["calibrationReport"];
                x.calibrationOffset = i["calibrationOffset"];
                if (x.id.isEmpty() || x.offset < 1 || x.max <= x.min) { error = T8 ("Ungültiges Element: ") + x.id; return false; }
                p.inputs.push_back (x);
            }
        if (const auto* list = hid["outputs"].getArray())
            for (auto& o : *list)
            {
                Output x;
                x.offset = o["offset"];
                x.report = o["report"];
                x.layered = o["layered"];
                x.element = o["element"].toString();
                x.shift = o["shift"];
                x.meter = o.getProperty ("meter", x.meter);
                x.threshold = o["threshold"];
                x.on = o.getProperty ("on", x.on);
                x.off = o.getProperty ("off", x.off);
                if (x.offset < 1) { error = T8 ("Ungültige LED"); return false; }
                p.outputs.push_back (x);
            }
    }
    if (p.name.isEmpty() || (! p.isHid() && p.midiName.isEmpty()))
    {
        error = "Name oder Schnittstelle fehlt";
        return false;
    }
    return true;
}

void HidDecoder::decode (const std::vector<std::uint8_t>& r, const std::function<void (const InputEvent&)>& f)
{
    if (r.empty())
        return;
    using Kind = ControllerProfile::Input::Kind;
    // Zuerst alle Werte merken, Tasten vor Reglern melden: Shift wirkt so auf denselben Bericht.
    for (const bool buttons : { true, false })
        for (size_t i = 0; i < profile.inputs.size(); ++i)
        {
            const auto& in = profile.inputs[i];
            const auto at = (size_t) in.offset;
            const size_t bytes = in.kind == Kind::knob ? 2 : in.kind == Kind::wheel ? 4 : 1;
            if (r[0] != (in.report != 0 ? in.report : profile.inputReport) || (in.kind == Kind::button) != buttons || at + bytes > r.size())
                continue;
            if (buttons)
            {
                const int down = (r[at] & in.mask) != 0 ? 1 : 0;
                if (std::exchange (last[i], down) != down)
                    f ({ in.id, (double) down, down, true });
                continue;
            }
            if (in.kind == Kind::selector)
            {
                const int position = juce::jlimit (0, (int) in.max, r[at] >> in.shift & 3);
                if (std::exchange (last[i], position) != position)
                    f ({ in.id, position / in.max, position, false });
                continue;
            }
            if (in.kind == Kind::encoder || in.kind == Kind::wheel)
            {
                // Zähler laufen über; der kürzere Weg gilt.
                int moved = 0;
                if (in.kind == Kind::encoder)
                {
                    const int now = r[at] >> in.shift & 15;
                    moved = ((now - std::exchange (last[i], now)) & 15);
                    if (moved > 7) moved -= 16;
                }
                else
                {
                    const auto now = (std::uint32_t) r[at] | (std::uint32_t) r[at + 1] << 8 | (std::uint32_t) r[at + 2] << 16 | (std::uint32_t) r[at + 3] << 24;
                    moved = (int) (now - (std::uint32_t) std::exchange (last[i], (int) now));
                }
                if (known[i] && moved != 0)
                    f ({ in.id, 0.0, 0, false, true, moved * in.steps });
                known[i] = true;
                continue;
            }
            const int raw = r[at] | r[at + 1] << 8;
            const double span = in.max - in.min, margin = span * 0.002;
            const bool edge = raw <= in.min + margin || raw >= in.max - margin;
            if (raw == last[i] || (last[i] >= 0 && std::abs (raw - last[i]) < 4 && ! edge))
                continue;
            last[i] = raw;
            double v = juce::jlimit (0.0, 1.0, (raw - in.min - margin) / (span - 2.0 * margin));
            if (in.centre)
            {
                constexpr double dead = 0.02;
                const double d = v - 0.5;
                v = std::abs (d) <= dead ? 0.5 : 0.5 + (d > 0 ? d - dead : d + dead) * 0.5 / (0.5 - dead);
            }
            f ({ in.id, v, raw, false });
        }
}

/*  Traktor Kontrol Z1: Belegung der Berichte nach der öffentlichen Beschreibung des Mixxx-Projekts,
    Berichtsgrößen und Kalibrierung am Gerät ausgelesen. Eigene Umsetzung. */
static const char* const z1 = R"json({
"name": "Traktor Kontrol Z1",
"note": "Shift = MODE-Taste. Shift + FX: Play. Shift + Kopfhörer: Cue. Shift + EQ und Filter: Parameter und Dry/Wet von FX 1 (links) und FX 2 (rechts).",
"hid": { "vendor": "17cc", "product": "1210", "inputReport": 1, "outputReport": 128,
 "inputs": [
  {"id":"gain.a","name":"Gain links","offset":1,"centre":true}, {"id":"high.a","name":"High links","offset":3,"centre":true},
  {"id":"mid.a","name":"Mid links","offset":5,"centre":true}, {"id":"low.a","name":"Low links","offset":7,"centre":true},
  {"id":"filter.a","name":"Filter links","offset":9,"centre":true},
  {"id":"gain.b","name":"Gain rechts","offset":11,"centre":true}, {"id":"high.b","name":"High rechts","offset":13,"centre":true},
  {"id":"mid.b","name":"Mid rechts","offset":15,"centre":true}, {"id":"low.b","name":"Low rechts","offset":17,"centre":true},
  {"id":"filter.b","name":"Filter rechts","offset":19,"centre":true},
  {"id":"cuemix","name":"Cue Mix","offset":21},
  {"id":"fader.a","name":"Fader links","offset":23,"max":4087,"calibrationReport":210,"calibrationOffset":21},
  {"id":"fader.b","name":"Fader rechts","offset":25,"max":4087,"calibrationReport":210,"calibrationOffset":25},
  {"id":"crossfader","name":"Crossfader","offset":27,"max":4087,"calibrationReport":210,"calibrationOffset":29,"centre":true},
  {"id":"cue.a","name":"Kopfhörer links","offset":29,"mask":16}, {"id":"cue.b","name":"Kopfhörer rechts","offset":29,"mask":1},
  {"id":"fx.a","name":"FX links","offset":29,"mask":4}, {"id":"fx.b","name":"FX rechts","offset":29,"mask":8},
  {"id":"mode","name":"MODE","offset":29,"mask":2} ],
 "outputs": [
  {"offset":1,"meter":0,"threshold":-30}, {"offset":2,"meter":0,"threshold":-15}, {"offset":3,"meter":0,"threshold":-6}, {"offset":4,"meter":0,"threshold":-3},
  {"offset":5,"meter":0,"threshold":0}, {"offset":6,"meter":0,"threshold":3}, {"offset":7,"meter":0,"threshold":6},
  {"offset":8,"meter":1,"threshold":-30}, {"offset":9,"meter":1,"threshold":-15}, {"offset":10,"meter":1,"threshold":-6}, {"offset":11,"meter":1,"threshold":-3},
  {"offset":12,"meter":1,"threshold":0}, {"offset":13,"meter":1,"threshold":3}, {"offset":14,"meter":1,"threshold":6},
  {"offset":15,"element":"cue.a","off":10}, {"offset":16,"element":"cue.b","off":10},
  {"offset":17,"element":"fx.a","shift":true}, {"offset":18,"element":"fx.a","off":10}, {"offset":19,"element":"mode","off":10},
  {"offset":20,"element":"fx.b","shift":true}, {"offset":21,"element":"fx.b","off":10} ] },
"bindings": [
 {"source":"gain.a","target":"mixer.ch.1.gain"}, {"source":"high.a","target":"mixer.ch.1.eq.high"}, {"source":"mid.a","target":"mixer.ch.1.eq.mid"},
 {"source":"low.a","target":"mixer.ch.1.eq.low"}, {"source":"filter.a","target":"mixer.ch.1.filter"}, {"source":"fader.a","target":"mixer.ch.1.fader"},
 {"source":"gain.b","target":"mixer.ch.2.gain"}, {"source":"high.b","target":"mixer.ch.2.eq.high"}, {"source":"mid.b","target":"mixer.ch.2.eq.mid"},
 {"source":"low.b","target":"mixer.ch.2.eq.low"}, {"source":"filter.b","target":"mixer.ch.2.filter"}, {"source":"fader.b","target":"mixer.ch.2.fader"},
 {"source":"cuemix","target":"mixer.cuemix"}, {"source":"crossfader","target":"mixer.crossfader"},
 {"source":"cue.a","target":"mixer.ch.1.cue","mode":"button"}, {"source":"cue.b","target":"mixer.ch.2.cue","mode":"button"},
 {"source":"fx.a","target":"fx.1.on","mode":"button"}, {"source":"fx.b","target":"fx.2.on","mode":"button"},
 {"source":"mode","target":"controller.shift","mode":"button"},
 {"source":"fx.a","target":"deck.1.play","mode":"button","shift":true}, {"source":"fx.b","target":"deck.2.play","mode":"button","shift":true},
 {"source":"cue.a","target":"deck.1.cue","mode":"button","shift":true}, {"source":"cue.b","target":"deck.2.cue","mode":"button","shift":true},
 {"source":"high.a","target":"fx.1.param.1","shift":true}, {"source":"mid.a","target":"fx.1.param.2","shift":true}, {"source":"low.a","target":"fx.1.param.3","shift":true},
 {"source":"filter.a","target":"fx.1.mix","shift":true},
 {"source":"high.b","target":"fx.2.param.1","shift":true}, {"source":"mid.b","target":"fx.2.param.2","shift":true}, {"source":"low.b","target":"fx.2.param.3","shift":true},
 {"source":"filter.b","target":"fx.2.mix","shift":true} ]
})json";

std::vector<ControllerProfile> ControllerProfile::builtIn()
{
    std::vector<ControllerProfile> list (1);
    juce::String error;
    const bool ok = parse (T8 (z1), list[0], error);
    jassert (ok);
    juce::ignoreUnused (ok);
    list.push_back (makeKontrolS4Mk3());
    return list;
}
}
