#include "Layout.h"
#include <algorithm>
#include <cmath>

namespace dj::light
{
bool isLayoutControl (const juce::String& id)
{
    return (id.startsWith ("light.") || id.startsWith ("video.")) && id != "light.strobe" && id != "video.strobe";
}

bool isMacroControl (const juce::String& id)
{
    return isLayoutControl (id) && id != "light.store" && ! id.startsWith ("light.macro.") && ! id.endsWith (".flash");
}

double tidyWait (double s) { return ! std::isfinite (s) || s <= 0.0 ? 0.0 : juce::jlimit (shortestWait, 600.0, s); }

juce::Rectangle<float> keepInside (juce::Rectangle<float> r)
{
    const auto clean = [] (float v, float low, float high, float fallback) { return std::isfinite (v) ? juce::jlimit (low, high, v) : fallback; };
    const float w = clean (r.getWidth(), 20.0f, layoutWidth, 70.0f), h = clean (r.getHeight(), 20.0f, layoutHeight, 70.0f);
    return { clean (r.getX(), 0.0f, layoutWidth - w, 0.0f), clean (r.getY(), 0.0f, layoutHeight - h, 0.0f), w, h };
}

juce::Rectangle<float> freePlace (const Layout& l, float w, float h)
{
    for (float y = layoutGrid; y + h <= layoutHeight; y += layoutGrid)
        for (float x = layoutGrid; x + w <= layoutWidth;)
        {
            const juce::Rectangle<float> r (x, y, w, h);
            const auto hit = std::find_if (l.items.begin(), l.items.end(), [&] (auto& i) { return i.kind != ItemKind::image && i.area.intersects (r); });
            if (hit == l.items.end()) return r;
            x = std::ceil ((hit->area.getRight() + 1.0f) / layoutGrid) * layoutGrid;
        }
    return keepInside ({ layoutGrid, layoutGrid, w, h });        // voll: übereinander ist besser als gar nicht
}

void arrange (Layout& l, const std::vector<int>& items, Arrangement how)
{
    if (items.size() < 2) return;
    const auto at = [&] (size_t n) -> juce::Rectangle<float>& { return l.items[(size_t) items[n]].area; };
    auto bounds = at (0);
    float w = 0.0f, h = 0.0f;
    for (size_t i = 0; i < items.size(); ++i)
    {
        bounds = bounds.getUnion (at (i));
        w = juce::jmax (w, at (i).getWidth());
        h = juce::jmax (h, at (i).getHeight());
    }
    const auto n = (float) items.size();
    if (how == Arrangement::circle)
    {
        const float wanted = juce::jmax (bounds.getWidth() - w, bounds.getHeight() - h, n * (juce::jmax (w, h) + layoutGrid) / juce::MathConstants<float>::pi) * 0.5f;
        const float radius = juce::jmin (wanted, (layoutWidth - w) * 0.5f, (layoutHeight - h) * 0.5f);
        const juce::Point<float> centre (juce::jlimit (radius + w * 0.5f, layoutWidth - radius - w * 0.5f, bounds.getCentreX()),
                                         juce::jlimit (radius + h * 0.5f, layoutHeight - radius - h * 0.5f, bounds.getCentreY()));
        for (size_t i = 0; i < items.size(); ++i)                // oben beginnend, im Uhrzeigersinn
            at (i) = keepInside (at (i).withCentre (centre.getPointOnCircumference (radius, juce::MathConstants<float>::twoPi * (float) i / n)));
        return;
    }
    const int columns = how == Arrangement::row ? (int) items.size() : how == Arrangement::column ? 1 : (int) std::ceil (std::sqrt (n * h / w * 16.0f / 9.0f));
    const int rows = ((int) items.size() + columns - 1) / columns;
    // Passt es nicht, rücken die Elemente zusammen.
    const float dx = columns > 1 ? juce::jmin (w + layoutGrid, (layoutWidth - w) / (float) (columns - 1)) : 0.0f, dy = rows > 1 ? juce::jmin (h + layoutGrid, (layoutHeight - h) / (float) (rows - 1)) : 0.0f;
    const float x = juce::jlimit (0.0f, layoutWidth - w - dx * (float) (columns - 1), bounds.getX()), y = juce::jlimit (0.0f, layoutHeight - h - dy * (float) (rows - 1), bounds.getY());
    for (int i = 0; i < (int) items.size(); ++i)
        at ((size_t) i).setPosition (x + dx * (float) (i % columns), y + dy * (float) (i / columns));
}

std::vector<int> lampsInside (const Layout& l, juce::Point<float> from, juce::Point<float> to)
{
    const juce::Rectangle<float> frame (from, to);
    const auto d = to - from;
    // Die längere Seite des Rahmens zählt zuerst, damit Reihen nicht durcheinandergeraten.
    const bool wide = std::abs (d.x) >= std::abs (d.y);
    struct Hit { int lamp; float first, second; };
    std::vector<Hit> hits;
    for (auto& i : l.items)
        if (const auto c = i.area.getCentre(); i.kind == ItemKind::lamp && frame.contains (c))
        {
            const float x = d.x < 0.0f ? -c.x : c.x, y = d.y < 0.0f ? -c.y : c.y;
            hits.push_back ({ i.lamp, wide ? x : y, wide ? y : x });
        }
    std::stable_sort (hits.begin(), hits.end(), [] (auto& a, auto& b) { return juce::exactlyEqual (a.first, b.first) ? a.second < b.second : a.first < b.first; });
    std::vector<int> result;
    for (auto& h : hits)
        if (std::find (result.begin(), result.end(), h.lamp) == result.end()) result.push_back (h.lamp);
    return result;
}

//==============================================================================
static constexpr const char* kindNames[] { "lampe", "taste", "bild", "text" };

juce::var layoutToVar (const Layout& l)
{
    juce::Array<juce::var> list;
    for (auto& i : l.items)
    {
        auto* o = new juce::DynamicObject();
        list.add (juce::var (o));
        o->setProperty ("art", kindNames[(size_t) i.kind]);
        if (i.kind == ItemKind::lamp) o->setProperty ("lampe", i.lamp);
        if (i.kind == ItemKind::control) o->setProperty ("funktion", i.control);
        o->setProperty ("x", i.area.getX());
        o->setProperty ("y", i.area.getY());
        o->setProperty ("breite", i.area.getWidth());
        o->setProperty ("hoehe", i.area.getHeight());
        if (i.label.isNotEmpty()) o->setProperty ("text", i.label);
        if (i.colour != 0) o->setProperty ("farbe", juce::String::toHexString ((int) i.colour));
        if (i.image.isNotEmpty()) o->setProperty ("bild", i.image);
    }
    return list;
}

Layout layoutFromVar (const juce::var& v)
{
    Layout l;
    if (const auto* list = v.getArray())
        for (auto& o : *list)
        {
            if ((int) l.items.size() >= maxLayoutItems) break;
            const auto kind = std::find_if (std::begin (kindNames), std::end (kindNames), [art = o["art"].toString()] (auto* n) { return art == n; });
            if (kind == std::end (kindNames)) continue;
            LayoutItem i;
            i.kind = (ItemKind) (kind - std::begin (kindNames));
            i.lamp = (int) o["lampe"];
            i.control = o["funktion"].toString();
            i.area = keepInside ({ (float) o["x"], (float) o["y"], (float) o["breite"], (float) o["hoehe"] });
            i.label = o["text"].toString();
            i.colour = (juce::uint32) o["farbe"].toString().getHexValue32();
            i.image = juce::File::createLegalFileName (o["bild"].toString());       // kein Pfad aus dem Ordner heraus
            if (i.kind == ItemKind::control && ! isLayoutControl (i.control)) continue;
            l.items.push_back (std::move (i));
        }
    return l;
}

juce::var macroToVar (const Macro& m)
{
    juce::Array<juce::var> list;
    for (auto& s : m.steps)
    {
        auto* o = new juce::DynamicObject();
        list.add (juce::var (o));
        o->setProperty ("funktion", s.control);
        o->setProperty ("wert", s.value);
        o->setProperty ("pause", s.wait);
    }
    return list;
}

Macro macroFromVar (const juce::var& v)
{
    Macro m;
    if (const auto* list = v.getArray())
        for (auto& o : *list)
            if (const auto id = o["funktion"].toString(); isMacroControl (id) && (int) m.steps.size() < maxMacroSteps)
                if (const double value = (double) o["wert"]; std::isfinite (value)) m.steps.push_back ({ id, value, tidyWait ((double) o["pause"]) });
    return m;
}
}
