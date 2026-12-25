#include "CurveEditor.h"

namespace dj
{
using namespace light;
namespace
{
constexpr float headHeight = 20.0f, railHeight = 16.0f, reach = 9.0f;

juce::Colour colourOf (int p)
{
    switch (p)
    {
        case 0:  return juce::Colour (0xfff3f4f6);
        case 2:  return juce::Colour (0xfff87171);
        case 3:  return juce::Colour (0xff4ade80);
        case 4:  return juce::Colour (0xff60a5fa);
        case 5:  return juce::Colour (0xffd6d3d1);
        case 6:  return juce::Colour (0xfffbbf24);
        case 7:  return juce::Colour (0xffa78bfa);
        case 8:  return juce::Colour (0xfffb923c);
        case 9:  return juce::Colour (0xff2dd4bf);
        default: return juce::Colour::fromHSV ((float) (p * 47 % 100) / 100.0f, 0.4f, 0.9f, 1.0f);
    }
}
}

CurveEditor::CurveEditor()
{
    setName ("Verlauf");
    setTooltip (T8 ("Punkt ziehen: Wert und Zeitpunkt. Doppelklick: Zwischenpunkt setzen. Rechtsklick auf einen Punkt: entfernen, springen oder überblenden.\n"
                    "Unten: Grenzen der Schritte und Ende der Überblendung verschieben. Umschalt hält den Zeitpunkt fest, Strg rastet nicht ein."));
}

void CurveEditor::set (const Phaser& p, int step)
{
    phaser = p;
    selected = step;
    const auto all = p.parameters();
    if (! all.empty() && std::find (all.begin(), all.end(), parameter) == all.end()) parameter = all.front();
    repaint();
}

void CurveEditor::setPlayhead (double t)
{
    playhead = t;
    repaint();
}

juce::Rectangle<float> CurveEditor::plot() const
{
    return getLocalBounds().toFloat().withTrimmedTop (headHeight + 6.0f).withTrimmedBottom (bySound() ? 10.0f : railHeight + 12.0f).reduced (12.0f, 0.0f);
}
juce::Rectangle<float> CurveEditor::rail() const
{
    const auto p = plot();
    return bySound() ? juce::Rectangle<float>() : p.withY (p.getBottom() + 8.0f).withHeight (railHeight);
}

std::vector<std::pair<int, juce::Rectangle<float>>> CurveEditor::names() const
{
    std::vector<std::pair<int, juce::Rectangle<float>>> list;
    float x = 8.0f;
    for (const int p : phaser.parameters())
    {
        const float w = juce::GlyphArrangement::getStringWidth (uiFont (12.0f), T8 (lightParameters[(size_t) p].name)) + 24.0f;
        if (x + w > (float) getWidth()) break;
        list.push_back ({ p, { x, 2.0f, w, headHeight } });
        x += w;
    }
    return list;
}

double CurveEditor::lowest (int p) const { return phaser.relative && (p == 8 || p == 9) ? -1.0 : 0.0; }
float CurveEditor::yOf (int p, double v) const { const auto a = plot(); const double low = lowest (p); return a.getBottom() - (float) ((v - low) / (1.0 - low)) * a.getHeight(); }
double CurveEditor::valueAt (float y) const
{
    const auto a = plot();
    const double low = lowest (parameter);
    return juce::jlimit (low, 1.0, std::round ((low + (1.0 - low) * (a.getBottom() - y) / juce::jmax (1.0f, a.getHeight())) * 100.0) / 100.0);
}

double CurveEditor::endOf (int step) const
{
    const int n = (int) phaser.steps.size();
    if (bySound()) return n > 1 ? (double) step / (n - 1) : 0.0;
    double total = 0.0, end = 0.0;
    for (int i = 0; i < n; ++i) { total += phaser.steps[(size_t) i].width; if (i <= step) end = total; }
    return total > 0.0 ? end / total : 0.0;
}

juce::Point<float> CurveEditor::pointAt (int step) const
{
    const auto& values = phaser.steps[(size_t) step].values;
    const auto v = values.find (parameter);
    return { xOf (endOf (step)), yOf (parameter, v != values.end() ? v->second : 0.0) };
}

double CurveEditor::snapped (double t) const
{
    if (juce::ModifierKeys::currentModifiers.isCtrlDown()) return t;
    const double units = juce::jmax (1.0, phaser.beats * 2.0), near = std::round (t * units) / units;      // halbe Schläge
    return std::abs (near - t) * plot().getWidth() < 6.0 ? near : t;
}

CurveEditor::Grip CurveEditor::gripAt (juce::Point<float> at) const
{
    if (phaser.isEmpty()) return {};
    for (auto& [p, area] : names()) if (area.contains (at)) return { Part::name, p };
    const int n = (int) phaser.steps.size();
    Grip best;
    float distance = reach;
    for (int i = 0; i < n; ++i)
        if (const float d = pointAt (i).getDistanceFrom (at); d < distance) { distance = d; best = { Part::point, i }; }
    if (best.part != Part::none || bySound()) return best;
    if (const auto r = rail(); r.expanded (6.0f, 4.0f).contains (at))
    {
        // Grenzen gehen vor; das Ende der Überblendung liegt oft genau darauf und ist dann in der oberen Hälfte erreichbar.
        const bool upper = at.y < r.getCentreY();
        Grip border, fade;
        for (int i = 0; i < n; ++i)
        {
            const double start = i > 0 ? endOf (i - 1) : 0.0, end = endOf (i);
            if (i < n - 1 && std::abs (xOf (end) - at.x) < 6.0f) border = { Part::border, i };
            if (n > 1 && std::abs (xOf (start + (end - start) * phaser.steps[(size_t) i].transition) - at.x) < 6.0f) fade = { Part::fade, i };
        }
        if (upper && fade.part != Part::none) return fade;
        if (border.part != Part::none) return border;
        return fade;
    }
    return {};
}

void CurveEditor::mouseMove (const juce::MouseEvent& e)
{
    const auto now = gripAt (e.position);
    setMouseCursor (now.part == Part::border || now.part == Part::fade ? juce::MouseCursor::LeftRightResizeCursor : now.part == Part::point || now.part == Part::name ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    if (! (now == hover)) { hover = now; repaint(); }
}

void CurveEditor::mouseDown (const juce::MouseEvent& e)
{
    moved = false;
    grip = gripAt (e.position);
    if (grip.part == Part::name)
    {
        parameter = grip.index;
        grip = {};
        repaint();
        return;
    }
    if (grip.part == Part::none)
    {
        if (const auto r = rail(); r.contains (e.position))         // Schritt über die Zeitleiste wählen
            for (int i = 0; i < (int) phaser.steps.size(); ++i)
                if (e.position.x <= xOf (endOf (i))) { if (onSelect) onSelect (i); break; }
        return;
    }
    if (grip.part == Part::point) grabOffset = pointAt (grip.index) - e.position;
    if (onSelect) onSelect (grip.index);
    if (grip.part == Part::point && e.mods.isPopupMenu())
    {
        const int step = grip.index;
        grip = {};
        menu (step);
    }
}

void CurveEditor::mouseDrag (const juce::MouseEvent& e)
{
    if (grip.part == Part::none || onChange == nullptr || (! moved && e.getDistanceFromDragStart() < 3)) return;
    moved = true;
    const int i = grip.index;
    if (i >= (int) phaser.steps.size()) return;
    const auto at = grip.part == Part::point ? e.position + grabOffset : e.position;
    const double t = juce::jlimit (0.0, 1.0, (double) (at.x - plot().getX()) / juce::jmax (1.0f, plot().getWidth()));
    if (grip.part == Part::fade)
    {
        const double start = i > 0 ? endOf (i - 1) : 0.0, length = juce::jmax (1.0e-6, endOf (i) - start);
        const double fade = std::round (juce::jlimit (0.0, 1.0, (t - start) / length) * 100.0) / 100.0;
        return onChange ([i, fade] (Phaser& p) { p.steps[(size_t) i].transition = fade; }, false);
    }
    const bool time = ! bySound() && i < (int) phaser.steps.size() - 1 && ! (grip.part == Part::point && e.mods.isShiftDown());
    const double end = snapped (t), value = valueAt (at.y);
    onChange ([this, i, time, end, value, point = grip.part == Part::point] (Phaser& p)
    {
        if (point) p.steps[(size_t) i].values[parameter] = value;
        if (time) moveStepEnd (p, i, end);
    }, false);
}

void CurveEditor::mouseUp (const juce::MouseEvent&)
{
    if (std::exchange (moved, false) && onChange) onChange ([] (Phaser&) {}, true);
    grip = {};
}

void CurveEditor::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (onChange == nullptr) return;
    if (phaser.isEmpty())
        return onChange ([] (Phaser& p) { p.steps = { { { { 0, 1.0 } } }, { { { 0, 0.0 } } } }; }, true);
    if (gripAt (e.position).part != Part::none || ! plot().expanded (4.0f).contains (e.position) || phaser.steps.size() >= 32) return;
    const double t = juce::jlimit (0.0, 1.0, (double) (e.position.x - plot().getX()) / juce::jmax (1.0f, plot().getWidth())), value = valueAt (e.position.y);
    int added = -1;
    onChange ([&] (Phaser& p)
    {
        added = insertStep (p, bySound() ? t : snapped (t));
        if (added >= 0) p.steps[(size_t) added].values[parameter] = value;
    }, true);
    if (added >= 0 && onSelect) onSelect (added);
}

void CurveEditor::menu (int step)
{
    juce::PopupMenu m;
    const auto edit = [this] (std::function<void (Phaser&)> f) { return [safe = SafePointer<CurveEditor> (this), f] { if (safe != nullptr && safe->onChange) safe->onChange (f, true); }; };
    const auto fade = [step] (double v) { return [step, v] (Phaser& p) { if (step < (int) p.steps.size()) p.steps[(size_t) step].transition = v; }; };
    m.addItem (T8 ("Weich hierher überblenden"), true, phaser.steps[(size_t) step].transition >= 0.99, edit (fade (1.0)));
    m.addItem ("Hart hierher springen", true, phaser.steps[(size_t) step].transition <= 0.0, edit (fade (0.0)));
    m.addSeparator();
    m.addItem ("Punkt entfernen", phaser.steps.size() > 1, false, edit ([step] (Phaser& p) { light::removeStep (p, step); }));
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition());
}

void CurveEditor::paint (juce::Graphics& g)
{
    const auto area = plot();
    g.setColour (colours::sunken);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 4.0f);
    g.setFont (uiFont (12.0f));
    if (phaser.isEmpty())
    {
        g.setColour (colours::dimText);
        g.drawText (T8 ("Leerer Platz: Doppelklick beginnt einen Verlauf"), getLocalBounds(), juce::Justification::centred);
        return;
    }
    // Raster: Viertel der Höhe, bei Takt die ganzen Schläge
    g.setColour (colours::outline.withAlpha (0.45f));
    for (int i = 0; i <= 4; ++i) g.fillRect (area.getX(), area.getY() + area.getHeight() * (float) i / 4.0f - 0.5f, area.getWidth(), 1.0f);
    const int lines = bySound() ? 4 : juce::jlimit (1, 64, juce::roundToInt (phaser.beats));
    for (int i = 0; i <= lines; ++i) g.fillRect (area.getX() + area.getWidth() * (float) i / (float) lines - 0.5f, area.getY(), 1.0f, area.getHeight());

    const auto draw = [&] (int p, bool active)
    {
        const auto wave = previewWave (phaser, p);
        juce::Path path;
        const int columns = juce::jmax (2, (int) area.getWidth());
        for (int x = 0; x <= columns; ++x)
        {
            const double t = juce::jmin (0.999999, (double) x / columns);
            const double v = bySound() ? wave.atLevel (t, true) : wave.at ({ t });
            const float px = area.getX() + (float) x, py = juce::jlimit (area.getY(), area.getBottom(), yOf (p, v));
            if (x == 0) path.startNewSubPath (px, py); else path.lineTo (px, py);
        }
        g.setColour (colourOf (p).withAlpha (active ? 1.0f : 0.4f));
        g.strokePath (path, juce::PathStrokeType (active ? 2.0f : 1.2f));
    };
    for (const int p : phaser.parameters()) if (p != parameter) draw (p, false);
    draw (parameter, true);

    if (playhead >= 0.0)
    {
        g.setColour (colours::accent.withAlpha (0.8f));
        g.fillRect (xOf (playhead) - 0.75f, area.getY(), 1.5f, area.getHeight());
    }
    for (int i = 0; i < (int) phaser.steps.size(); ++i)
    {
        const bool hot = hover == Grip { Part::point, i } || grip == Grip { Part::point, i };
        const auto dot = juce::Rectangle<float> (hot ? 13.0f : 10.0f, hot ? 13.0f : 10.0f).withCentre (pointAt (i));
        g.setColour (i == selected ? colours::accent : colours::sunken);
        g.fillEllipse (dot);
        g.setColour (colourOf (parameter));
        g.drawEllipse (dot, 2.0f);
    }

    // Zeitleiste: je Schritt ein Feld, der schräge Teil ist die Überblendung
    if (const auto r = rail(); ! r.isEmpty())
        for (int i = 0; i < (int) phaser.steps.size(); ++i)
        {
            const float from = xOf (i > 0 ? endOf (i - 1) : 0.0), to = xOf (endOf (i)), full = from + (to - from) * (float) phaser.steps[(size_t) i].transition;
            const auto field = juce::Rectangle<float>::leftTopRightBottom (from + 0.5f, r.getY(), to - 0.5f, r.getBottom());
            g.setColour (colours::panel);
            g.fillRect (field);
            juce::Path shape;
            shape.startNewSubPath (field.getX(), field.getBottom());
            shape.lineTo (juce::jlimit (field.getX(), field.getRight(), full), field.getY());
            shape.lineTo (field.getTopRight());
            shape.lineTo (field.getBottomRight());
            shape.closeSubPath();
            g.setColour (colours::accent.withAlpha (i == selected ? 0.85f : 0.35f));
            g.fillPath (shape);
            const bool hotFade = hover == Grip { Part::fade, i }, hotBorder = hover == Grip { Part::border, i };
            if (hotFade || hotBorder)
            {
                g.setColour (colours::text);
                g.fillRect ((hotFade ? full : to) - 1.0f, r.getY() - 2.0f, 2.0f, r.getHeight() + 4.0f);
            }
            if (field.getWidth() > 16.0f)
            {
                g.setColour (colours::text);
                g.drawText (juce::String (i + 1), field, juce::Justification::centred);
            }
        }

    for (auto& [p, box] : names())
    {
        const bool active = p == parameter;
        g.setColour (colourOf (p).withAlpha (active ? 1.0f : 0.5f));
        g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ box.getX() + 6.0f, box.getCentreY() }));
        g.setColour (active ? colours::text : colours::dimText);
        g.drawText (T8 (lightParameters[(size_t) p].name), box.withTrimmedLeft (14.0f), juce::Justification::centredLeft);
    }
    // Zahlenwert des gewählten Punkts
    if (selected < (int) phaser.steps.size() && (names().empty() || names().back().second.getRight() < (float) getWidth() - 130.0f))
    {
        const auto& values = phaser.steps[(size_t) selected].values;
        const auto v = values.find (parameter);
        juce::String text (juce::roundToInt ((v != values.end() ? v->second : 0.0) * 100.0));
        text << " %" << (bySound() ? juce::String() : "  bei " + juce::String (endOf (selected) * phaser.beats, 2).replaceCharacter ('.', ',') + T8 (" Schlägen"));
        g.setColour (colours::dimText);
        g.drawText (text, getLocalBounds().toFloat().removeFromTop (headHeight + 4.0f).withTrimmedRight (10.0f), juce::Justification::centredRight);
    }
}
}
