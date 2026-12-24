#include "ControlRegistry.h"
#include <cmath>
#include <stdexcept>

namespace dj
{
Control::Control (ControlSpec s) : spec (std::move (s)), value (spec.defaultValue) {}

void Control::set (double v) noexcept
{
    if (! std::isfinite (v))
        return;

    v = juce::jlimit (spec.min, spec.max, v);

    if (spec.kind == ControlKind::toggle || spec.kind == ControlKind::trigger)
        v = v >= 0.5 ? 1.0 : 0.0;
    else if (spec.kind == ControlKind::stepped)
        v = std::round (v);

    const double previous = value.exchange (v, std::memory_order_relaxed);
    if (juce::exactlyEqual (previous, v))
        return;

    if (previous < 0.5 && v >= 0.5)
        presses.fetch_add (1, std::memory_order_release);
    dirty.store (true, std::memory_order_release);
}

Control& ControlRegistry::add (ControlSpec spec)
{
    if (spec.id.isEmpty() || byId.contains (spec.id))
        throw std::logic_error (("Ungueltige oder doppelte Control-ID: " + spec.id).toStdString());

    auto& c = *controls.emplace_back (std::make_unique<Control> (std::move (spec)));
    byId.emplace (c.spec.id, &c);
    return c;
}

Control* ControlRegistry::find (const juce::String& id) const
{
    const auto it = byId.find (id);
    return it != byId.end() ? it->second : nullptr;
}

Control& ControlRegistry::get (const juce::String& id) const
{
    if (auto* c = find (id))
        return *c;

    throw std::logic_error (("Unbekannte Control-ID: " + id).toStdString());
}

int ControlRegistry::markImplemented (const juce::String& wildcard)
{
    int count = 0;
    for (auto& c : controls)
        if (c->spec.id.matchesWildcard (wildcard, false))
        {
            c->implemented.store (true, std::memory_order_relaxed);
            ++count;
        }

    jassert (count > 0);
    return count;
}

ControlRegistry::Subscription ControlRegistry::subscribe (const juce::String& id, Callback callback)
{
    auto subscription = std::make_shared<Callback> (std::move (callback));
    listeners[&get (id)].push_back (subscription);
    return subscription;
}

void ControlRegistry::dispatchChanges()
{
    for (auto& c : controls)
    {
        if (! c->dirty.exchange (false, std::memory_order_acquire))
            continue;

        const auto it = listeners.find (c.get());
        if (it == listeners.end())
            continue;

        std::erase_if (it->second, [] (auto& w) { return w.expired(); });

        // Kopie: Callbacks dürfen Abos anlegen oder beenden.
        const auto current = it->second;
        for (auto& weak : current)
            if (auto callback = weak.lock())
                (*callback) (c->get());
    }
}
}
