#include "Mapping.h"
#include "core/Text.h"
#include <set>

namespace dj
{
static const juce::StringArray modeNames { "button", "absolute", "relative" }, actionNames { "automatic", "toggle", "hold", "set" },
                               codeNames { "twosComplement", "signBit", "offset64" };

juce::var Binding::toVar() const
{
    auto* o = new juce::DynamicObject();
    const Binding defaults;
    o->setProperty ("source", source);
    o->setProperty ("target", target);
    o->setProperty ("mode", modeNames[(int) mode]);
    // Nur Abweichungen vom Standard speichern, damit die Dateien lesbar bleiben.
    const auto put = [o] (const char* name, auto value, auto standard) { if (value != standard) o->setProperty (name, value); };
    put ("shift", shift, defaults.shift);
    put ("invert", invert, defaults.invert);
    put ("softTakeover", softTakeover, defaults.softTakeover);
    if (action != defaults.action) o->setProperty ("action", actionNames[(int) action]);
    put ("amount", amount, defaults.amount);
    if (code != defaults.code) o->setProperty ("code", codeNames[(int) code]);
    put ("sensitivity", sensitivity, defaults.sensitivity);
    put ("feedback", feedback, defaults.feedback);
    put ("motor", motor, defaults.motor);
    put ("ledOn", ledOn, defaults.ledOn);
    put ("ledOff", ledOff, defaults.ledOff);
    put ("follow", follow, defaults.follow);
    if (when.isNotEmpty())
    {
        o->setProperty ("when", when);
        o->setProperty ("is", is);
    }
    return o;
}

Binding Binding::fromVar (const juce::var& v)
{
    Binding b;
    const auto pick = [&v] (const char* name, const juce::StringArray& names, int fallback) { const int i = names.indexOf (v[name].toString()); return i >= 0 ? i : fallback; };
    b.source = v["source"].toString();
    b.target = v["target"].toString();
    b.mode = (BindingMode) pick ("mode", modeNames, (int) b.mode);
    b.shift = v.getProperty ("shift", b.shift);
    b.invert = v.getProperty ("invert", b.invert);
    b.softTakeover = v.getProperty ("softTakeover", b.softTakeover);
    b.action = (ButtonAction) pick ("action", actionNames, (int) b.action);
    b.amount = juce::jlimit (0.0, 1.0, (double) v.getProperty ("amount", b.amount));
    b.code = (RelativeCode) pick ("code", codeNames, (int) b.code);
    b.sensitivity = juce::jlimit (0.01, 100.0, (double) v.getProperty ("sensitivity", b.sensitivity));
    b.feedback = v.getProperty ("feedback", b.feedback);
    b.motor = v.getProperty ("motor", b.motor);
    b.ledOn = juce::jlimit (0, 127, (int) v.getProperty ("ledOn", b.ledOn));
    b.ledOff = juce::jlimit (0, 127, (int) v.getProperty ("ledOff", b.ledOff));
    b.follow = v.getProperty ("follow", b.follow);
    b.when = v["when"].toString();
    b.is = v["is"];
    return b;
}

juce::var bindingsToVar (const Bindings& bindings)
{
    juce::Array<juce::var> list;
    for (auto& b : bindings) list.add (b.toVar());
    return list;
}

Bindings bindingsFromVar (const juce::var& v, const ControlRegistry& registry, int* skipped)
{
    Bindings list;
    if (const auto* a = v.getArray())
        for (auto& item : *a)
        {
            auto b = Binding::fromVar (item);
            if (b.source.isNotEmpty() && registry.find (b.target) != nullptr && (b.when.isEmpty() || registry.find (b.when) != nullptr)) list.push_back (std::move (b));
            else if (skipped != nullptr)                                      ++*skipped;
        }
    return list;
}

juce::String describeSource (const juce::String& source)
{
    const auto p = juce::StringArray::fromTokens (source, ":", {});
    const auto channel = " (Kanal " + p[1] + ")";
    if (p[0] == "note")  return "Note " + p[2] + channel;
    if (p[0] == "cc")    return "CC " + p[2] + channel;
    if (p[0] == "cc14")  return "CC " + p[2] + "+" + juce::String (p[2].getIntValue() + 32) + " 14-Bit" + channel;
    if (p[0] == "pitch") return "Pitch Bend" + channel;
    return source;
}

//==============================================================================
double normaliseMidi (int value, int max)
{
    const int middle = (max + 1) / 2;
    return value <= middle ? 0.5 * value / middle : 0.5 + 0.5 * (value - middle) / (max - middle);
}

int decodeRelative (int raw, RelativeCode code)
{
    switch (code)
    {
        case RelativeCode::twosComplement: return raw < 64 ? raw : raw - 128;
        case RelativeCode::signBit:        return raw < 64 ? raw : -(raw - 64);
        case RelativeCode::offset64:       return raw - 64;
    }
    return 0;
}

void MidiDecoder::decode (const std::uint8_t* d, int size, const std::function<void (const InputEvent&)>& f)
{
    if (size < 3)
        return;
    const int channel = d[0] & 15, a = d[1] & 127, b = d[2] & 127;
    const auto prefix = ":" + juce::String (channel + 1);
    switch (d[0] & 0xf0)
    {
        case 0x90: f ({ "note" + prefix + ":" + juce::String (a), b / 127.0, b, true }); break;
        case 0x80: f ({ "note" + prefix + ":" + juce::String (a), 0.0, 0, true }); break;
        case 0xe0: f ({ "pitch" + prefix, normaliseMidi (a | b << 7, 16383), b, false }); break;
        case 0xb0:
            f ({ "cc" + prefix + ":" + juce::String (a), normaliseMidi (b, 127), b, false });
            if (a < 32)
                msb[(size_t) channel][(size_t) a] = (std::uint8_t) b;
            else if (a < 64)
                f ({ "cc14" + prefix + ":" + juce::String (a - 32), normaliseMidi (msb[(size_t) channel][(size_t) a - 32] << 7 | b, 16383), b, false });
            break;
        default: break;
    }
}

//==============================================================================
void LearnDetector::feed (const InputEvent& e, double ms)
{
    if (e.button && e.value <= 0.0 && seen.empty())
        return;                 // Loslassen einer schon vorher gedrückten Taste
    last = ms;
    auto it = std::find_if (seen.begin(), seen.end(), [&e] (auto& s) { return s.first == e.source; });
    if (it == seen.end())
        it = seen.insert (seen.end(), { e.source, {} });
    if (it->second.size() < 200)
        it->second.push_back ({ e.value, e.raw, e.button, e.relative, ms });
}

bool LearnDetector::finished (double ms)
{
    if (seen.empty())
        return false;
    size_t most = 0;
    for (auto& s : seen)
    {
        if (s.second.front().button)
        {
            result.source = s.first;
            result.mode = BindingMode::button;
            return true;
        }
        most = juce::jmax (most, s.second.size());
    }
    if (ms - last < 250.0 && most < 40)
        return false;

    // Das Element mit den meisten Signalen gewinnt; bei 14-Bit liefern beide Hälften gleich viele.
    const auto* best = &seen.front();
    for (auto& s : seen)
        if (! s.first.startsWith ("cc14") && s.second.size() > best->second.size())
            best = &s;
    result.source = best->first;
    result.mode = best->second.front().relative ? BindingMode::relative : BindingMode::absolute;
    if (! best->first.startsWith ("cc:"))
        return true;

    const auto p = juce::StringArray::fromTokens (best->first, ":", {});
    const int number = p[2].getIntValue(), base = number % 32;
    const auto find = [this, &p] (int cc) -> const std::vector<Entry>*
    {
        for (auto& s : seen) if (s.first == "cc:" + p[1] + ":" + juce::String (cc)) return &s.second;
        return nullptr;
    };
    if (number < 64)
        if (auto *hi = find (base), *lo = find (base + 32); hi != nullptr && lo != nullptr && hi->size() >= 2 && lo->size() >= 2)
        {
            result.source = "cc14:" + p[1] + ":" + juce::String (base);
            return true;
        }

    const auto& values = best->second;
    std::set<int> distinct;
    size_t repeated = 0;
    for (size_t i = 0; i < values.size(); ++i)
    {
        distinct.insert (values[i].raw);
        repeated += i > 0 && values[i].raw == values[i - 1].raw ? 1 : 0;
    }
    const auto all = [&distinct] (auto test) { return std::all_of (distinct.begin(), distinct.end(), test); };
    if (values.size() <= 4 && all ([] (int v) { return v == 0 || v == 127; }) && distinct.contains (127))
    {
        result.mode = BindingMode::button;
        return true;
    }
    // Ein Regler sendet nie zweimal denselben Wert, ein Drehgeber fast immer.
    if (values.size() >= 3 && repeated * 2 >= values.size() - 1)
    {
        const auto small = [] (int v) { return v >= 1 && v <= 10; };
        if (all ([small] (int v) { return small (v) || v >= 118; }))
        {
            result.mode = BindingMode::relative;
            result.code = RelativeCode::twosComplement;
        }
        else if (all ([] (int v) { return v >= 54 && v <= 74; }))
        {
            result.mode = BindingMode::relative;
            result.code = RelativeCode::offset64;
        }
        else if (all ([small] (int v) { return small (v) || (v >= 65 && v <= 74); }))
        {
            result.mode = BindingMode::relative;
            result.code = RelativeCode::signBit;
        }
    }
    return true;
}

//==============================================================================
MappingEngine::MappingEngine (ControlRegistry& r, JogTarget& j) : registry (r), jog (j), shiftControl (r.get ("controller.shift")) {}

void MappingEngine::setBindings (Bindings b)
{
    releaseAll();
    bindings = std::move (b);
    states.assign (bindings.size(), {});
    targets.clear();
    for (auto& x : bindings)
    {
        Target t;
        t.control = &registry.get (x.target);
        if (x.when.isNotEmpty())
            t.when = &registry.get (x.when);
        if (const int d = x.target.substring (5, 6).getIntValue(); x.follow && x.target.startsWith ("deck.") && (d == 1 || d == 2))
        {
            t.other = &registry.get ("deck." + juce::String (d + 2) + x.target.substring (6));
            t.side = &registry.get (d == 1 ? "controller.deck.left" : "controller.deck.right");
        }
        targets.push_back (t);
    }
}

bool MappingEngine::isActive (size_t i) const { return targets[i].when == nullptr || juce::roundToInt (targets[i].when->get()) == bindings[i].is; }

Control& MappingEngine::getTarget (size_t i) const
{
    const auto& t = targets[i];
    return t.side != nullptr && t.side->isOn() ? *t.other : *t.control;
}

static int jogDeck (const Control& c) { return c.spec.id.substring (5, 6).getIntValue() - 1; }

void MappingEngine::press (const Binding& b, State& s, Control& c)
{
    s.held = &c;
    if (b.target.endsWith (".jog.touch"))
        return jog.jogTouched (jogDeck (c), true);
    const double range = c.spec.max - c.spec.min;
    switch (b.action)
    {
        case ButtonAction::toggle: c.toggle(); return;
        case ButtonAction::hold:   c.set (c.spec.max); return;
        case ButtonAction::set:    c.set (c.spec.min + range * b.amount); return;
        case ButtonAction::automatic: break;
    }
    if (c.spec.kind == ControlKind::toggle)       c.toggle();
    else if (c.spec.kind == ControlKind::trigger) c.set (1.0);
    else if (c.spec.kind == ControlKind::stepped)
    {
        const double next = c.get() + (b.invert ? -1.0 : 1.0);
        c.set (next > c.spec.max ? c.spec.min : next < c.spec.min ? c.spec.max : next);
    }
    else c.set (c.spec.defaultValue);
}

void MappingEngine::release (const Binding& b, State& s)
{
    // Loslassen gilt dem Deck, auf dem gedrückt wurde, auch wenn inzwischen umgeschaltet ist.
    auto* held = std::exchange (s.held, nullptr);
    if (held == nullptr)
        return;
    auto& c = *held;
    if (b.target.endsWith (".jog.touch"))
        jog.jogTouched (jogDeck (c), false);
    else if (b.action == ButtonAction::hold || (b.action == ButtonAction::automatic && c.spec.kind == ControlKind::trigger))
        c.set (c.spec.min);
}

void MappingEngine::absolute (const Binding& b, State& s, Control& c, double value, bool adopt)
{
    const double v = b.invert ? 1.0 - value : value;
    if (c.spec.kind == ControlKind::trigger || c.spec.kind == ControlKind::toggle)
    {
        c.set (v >= 0.5 ? 1.0 : 0.0);
        return;
    }
    const double range = c.spec.max - c.spec.min, current = (c.get() - c.spec.min) / range, previous = std::exchange (s.last, v);
    if (b.softTakeover && ! adopt)
    {
        // Wurde der Wert anderswo geändert, muss der Regler ihn erst wieder einholen.
        if (s.engaged && ! juce::exactlyEqual (current, s.written))
            s.engaged = false;
        if (! s.engaged && (std::abs (v - current) < 0.02 || (previous >= 0.0 && (previous - current) * (v - current) <= 0.0)))
            s.engaged = true;
        if (! s.engaged)
            return;
    }
    s.engaged = true;
    c.set (c.spec.min + range * v);
    s.written = (c.get() - c.spec.min) / range;
}

void MappingEngine::relative (const Binding& b, State& s, Control& c, double steps)
{
    const double move = steps * b.sensitivity * (b.invert ? -1.0 : 1.0);
    if (b.target.endsWith (".jog"))
        return jog.jogMoved (jogDeck (c), move);
    if (c.spec.kind == ControlKind::continuous && c.spec.max < 1000.0)
    {
        c.set (c.get() + move * (c.spec.max - c.spec.min) / 128.0);
        return;
    }
    // Stufen: Bruchteile sammeln, damit kleine Empfindlichkeiten wirken.
    s.pending += move;
    if (const double whole = std::trunc (s.pending); whole != 0.0)
    {
        s.pending -= whole;
        if (c.spec.kind == ControlKind::trigger)
        {
            // Ein Taster am Drehgeber: jeder Schritt vorwärts ist ein Druck, für rückwärts gibt es eine zweite, umgekehrte Zuordnung.
            if (whole > 0.0) { c.set (1.0); c.set (0.0); }
            return;
        }
        c.set (c.get() + whole);
    }
}

void MappingEngine::handle (const InputEvent& e, bool adopt)
{
    bool hasShiftLayer = false;
    for (size_t i = 0; i < bindings.size(); ++i)
        hasShiftLayer = hasShiftLayer || (bindings[i].shift && bindings[i].source == e.source && isActive (i));
    const bool useShift = hasShiftLayer && isShift();

    for (size_t i = 0; i < bindings.size(); ++i)
    {
        const auto& b = bindings[i];
        auto& s = states[i];
        if (b.source != e.source)
            continue;
        const bool down = e.button ? e.value > 0.0 : e.value >= 0.5;
        if (b.shift != useShift || ! isActive (i))
        {
            // Andere Ebene: Tasten noch sauber loslassen, Regler neu einholen lassen.
            if (b.mode == BindingMode::button && ! down) release (b, s);
            s.engaged = false;
            if (b.mode == BindingMode::absolute) s.last = b.invert ? 1.0 - e.value : e.value;
            continue;
        }
        switch (b.mode)
        {
            case BindingMode::button:
                if (down && s.held == nullptr) press (b, s, getTarget (i));
                else if (! down)               release (b, s);
                break;
            case BindingMode::absolute: if (! e.relative) absolute (b, s, getTarget (i), e.value, adopt); break;
            case BindingMode::relative: if (! adopt) relative (b, s, getTarget (i), e.relative ? e.steps : decodeRelative (e.raw, b.code)); break;
        }
    }
}

void MappingEngine::releaseAll()
{
    for (size_t i = 0; i < states.size(); ++i)
        release (bindings[i], states[i]);
}
}
