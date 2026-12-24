#include "ProjectionMapping.h"
#include "core/Text.h"
#include <cmath>

namespace dj
{
Homography::Homography (const std::array<MapPoint, 4>& c)
{
    const double x0 = c[0].x, y0 = c[0].y, x1 = c[1].x, y1 = c[1].y, x2 = c[2].x, y2 = c[2].y, x3 = c[3].x, y3 = c[3].y;
    const double sx = x0 - x1 + x2 - x3, sy = y0 - y1 + y2 - y3, dx1 = x1 - x2, dx2 = x3 - x2, dy1 = y1 - y2, dy2 = y3 - y2;
    const double d = dx1 * dy2 - dx2 * dy1;
    const double g = std::abs (d) < 1.0e-12 ? 0.0 : (sx * dy2 - dx2 * sy) / d, h = std::abs (d) < 1.0e-12 ? 0.0 : (dx1 * sy - sx * dy1) / d;
    m = { x1 - x0 + g * x1, x3 - x0 + h * x3, x0, y1 - y0 + g * y1, y3 - y0 + h * y3, y0, g, h, 1.0 };
}

Homography::Projected Homography::project (MapPoint p) const noexcept
{
    return { (float) (m[0] * p.x + m[1] * p.y + m[2]), (float) (m[3] * p.x + m[4] * p.y + m[5]), (float) (m[6] * p.x + m[7] * p.y + m[8]) };
}

MapPoint Homography::unmap (MapPoint p) const noexcept
{
    // Adjunkte Matrix genügt, der Faktor kürzt sich.
    const double x = p.x, y = p.y;
    const double u = (m[4] * m[8] - m[5] * m[7]) * x + (m[2] * m[7] - m[1] * m[8]) * y + (m[1] * m[5] - m[2] * m[4]);
    const double v = (m[5] * m[6] - m[3] * m[8]) * x + (m[0] * m[8] - m[2] * m[6]) * y + (m[2] * m[3] - m[0] * m[5]);
    const double w = (m[3] * m[7] - m[4] * m[6]) * x + (m[1] * m[6] - m[0] * m[7]) * y + (m[0] * m[4] - m[1] * m[3]);
    return std::abs (w) < 1.0e-12 ? MapPoint() : MapPoint ((float) (u / w), (float) (v / w));
}

//==============================================================================
std::array<MapPoint, 4> MappingSlice::effectiveCorners() const
{
    if (juce::exactlyEqual (keystoneX, 0.0f) && juce::exactlyEqual (keystoneY, 0.0f))
        return corners;
    // Positiv: oben bzw. rechts schmaler; höchstens auf 20 %
    const float top = juce::jmax (0.0f, keystoneY) * 0.4f, bottom = juce::jmax (0.0f, -keystoneY) * 0.4f, right = juce::jmax (0.0f, keystoneX) * 0.4f, left = juce::jmax (0.0f, -keystoneX) * 0.4f;
    const Homography h (corners);
    return { h.map ({ top, left }), h.map ({ 1.0f - top, right }), h.map ({ 1.0f - bottom, 1.0f - right }), h.map ({ bottom, 1.0f - left }) };
}

void MappingSlice::setGridSize (int c, int r)
{
    c = juce::jlimit (1, maxCells, c);
    r = juce::jlimit (1, maxCells, r);
    std::vector<MapPoint> next;
    for (int y = 0; y <= r; ++y)
        for (int x = 0; x <= c; ++x)
            next.push_back (warp ((float) x / (float) c, (float) y / (float) r));
    columns = c;
    rows = r;
    grid = std::move (next);
}

MapPoint MappingSlice::warp (float u, float v) const noexcept
{
    if (grid.size() != (size_t) ((columns + 1) * (rows + 1)))
        return { u, v };
    // Außerhalb des Gitters gerade fortsetzen: Ein ebenes Gitter bleibt damit exakt eben.
    const auto at = [this] (int x, int y)
    {
        const auto inRow = [this] (int xx, int yy)
        {
            const auto p = [this, yy] (int i) { return grid[(size_t) (yy * (columns + 1) + i)]; };
            return xx < 0 ? p (0) * 2.0f - p (1) : xx > columns ? p (columns) * 2.0f - p (columns - 1) : p (xx);
        };
        return y < 0 ? inRow (x, 0) * 2.0f - inRow (x, 1) : y > rows ? inRow (x, rows) * 2.0f - inRow (x, rows - 1) : inRow (x, y);
    };
    const float fx = juce::jlimit (0.0f, 1.0f, u) * (float) columns, fy = juce::jlimit (0.0f, 1.0f, v) * (float) rows;
    const int cx = juce::jmin (columns - 1, (int) fx), cy = juce::jmin (rows - 1, (int) fy);
    const float tx = fx - (float) cx, ty = fy - (float) cy;
    if (! smooth)
        return (at (cx, cy) * (1.0f - tx) + at (cx + 1, cy) * tx) * (1.0f - ty) + (at (cx, cy + 1) * (1.0f - tx) + at (cx + 1, cy + 1) * tx) * ty;

    const auto weights = [] (float t) -> std::array<float, 4>          // Catmull-Rom: verläuft durch jeden Punkt
    {
        return { ((-0.5f * t + 1.0f) * t - 0.5f) * t, (1.5f * t - 2.5f) * t * t + 1.0f, ((-1.5f * t + 2.0f) * t + 0.5f) * t, (0.5f * t - 0.5f) * t * t };
    };
    const auto wx = weights (tx), wy = weights (ty);
    MapPoint sum;
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i)
            sum += at (cx + i - 1, cy + j - 1) * (wx[(size_t) i] * wy[(size_t) j]);
    return sum;
}

bool MappingSlice::contains (MapPoint p) const
{
    const auto c = effectiveCorners();
    bool inside = false;
    for (size_t i = 0, j = 3; i < 4; j = i++)
        if ((c[i].y > p.y) != (c[j].y > p.y) && p.x < (c[j].x - c[i].x) * (p.y - c[i].y) / (c[j].y - c[i].y) + c[i].x)
            inside = ! inside;
    return inside;
}

//==============================================================================
namespace
{
juce::var pointsToVar (const MapPoint* p, size_t n)
{
    juce::Array<juce::var> list;
    for (size_t i = 0; i < n; ++i) { list.add (p[i].x); list.add (p[i].y); }
    return list;
}

std::vector<MapPoint> pointsFromVar (const juce::var& v, int maximum)
{
    std::vector<MapPoint> points;
    if (const auto* a = v.getArray())
        for (int i = 0; i + 1 < a->size() && (int) points.size() < maximum; i += 2)
        {
            const double x = (*a)[i], y = (*a)[i + 1];
            points.push_back ({ (float) (std::isfinite (x) ? juce::jlimit (-4.0, 5.0, x) : 0.0), (float) (std::isfinite (y) ? juce::jlimit (-4.0, 5.0, y) : 0.0) });
        }
    return points;
}

float number (const juce::var& v, const char* key, float fallback, float min, float max)
{
    const auto x = v.getProperty (key, fallback);
    const double d = x;
    return std::isfinite (d) ? juce::jlimit (min, max, (float) d) : fallback;
}
}

juce::var Mapping::toVar() const
{
    juce::Array<juce::var> list;
    for (auto& s : screens)
    {
        juce::Array<juce::var> sliceList, maskList;
        for (auto& x : s.slices)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("name", x.name);
            o->setProperty ("enabled", x.enabled);
            o->setProperty ("crop", juce::Array<juce::var> { x.crop.getX(), x.crop.getY(), x.crop.getWidth(), x.crop.getHeight() });
            o->setProperty ("turns", x.turns);
            o->setProperty ("flipX", x.flipX);
            o->setProperty ("flipY", x.flipY);
            o->setProperty ("corners", pointsToVar (x.corners.data(), 4));
            o->setProperty ("keystoneX", x.keystoneX);
            o->setProperty ("keystoneY", x.keystoneY);
            o->setProperty ("columns", x.columns);
            o->setProperty ("rows", x.rows);
            o->setProperty ("grid", pointsToVar (x.grid.data(), x.grid.size()));
            o->setProperty ("smooth", x.smooth);
            o->setProperty ("blend", juce::Array<juce::var> { x.blend[0], x.blend[1], x.blend[2], x.blend[3] });
            o->setProperty ("gamma", x.gamma);
            o->setProperty ("brightness", x.brightness);
            o->setProperty ("red", x.red);
            o->setProperty ("green", x.green);
            o->setProperty ("blue", x.blue);
            sliceList.add (o);
        }
        for (auto& x : s.masks)
        {
            auto* o = new juce::DynamicObject();
            o->setProperty ("name", x.name);
            o->setProperty ("enabled", x.enabled);
            o->setProperty ("showInside", x.showInside);
            o->setProperty ("feather", x.feather);
            o->setProperty ("points", pointsToVar (x.points.data(), x.points.size()));
            maskList.add (o);
        }
        auto* o = new juce::DynamicObject();
        o->setProperty ("monitor", s.monitor);
        o->setProperty ("enabled", s.enabled);
        o->setProperty ("width", s.mode.width);
        o->setProperty ("height", s.mode.height);
        o->setProperty ("hertz", s.mode.hertz);
        o->setProperty ("slices", sliceList);
        o->setProperty ("masks", maskList);
        list.add (o);
    }
    auto* o = new juce::DynamicObject();
    o->setProperty ("version", 1);
    o->setProperty ("screens", list);
    return o;
}

Mapping Mapping::fromVar (const juce::var& v)
{
    Mapping m;
    m.screens.clear();
    if (const auto* list = v["screens"].getArray())
        for (auto& s : *list)
        {
            if ((int) m.screens.size() >= maxScreens)
                break;
            MappingScreen screen;
            screen.monitor = s["monitor"].toString();
            screen.enabled = s.getProperty ("enabled", true);
            screen.mode = { juce::jlimit (0, 16384, (int) s["width"]), juce::jlimit (0, 16384, (int) s["height"]), juce::jlimit (0, 1000, (int) s["hertz"]) };
            if (screen.mode.width == 0 || screen.mode.height == 0) screen.mode = {};
            if (const auto* slices = s["slices"].getArray())
                for (auto& x : *slices)
                {
                    if ((int) screen.slices.size() >= maxSlices)
                        break;
                    MappingSlice slice;
                    slice.name = x["name"].toString();
                    slice.enabled = x.getProperty ("enabled", true);
                    if (const auto c = pointsFromVar (x["crop"], 2); c.size() == 2)
                    {
                        const float cx = juce::jlimit (0.0f, 0.99f, c[0].x), cy = juce::jlimit (0.0f, 0.99f, c[0].y);
                        slice.crop = { cx, cy, juce::jlimit (0.01f, 1.0f - cx, c[1].x), juce::jlimit (0.01f, 1.0f - cy, c[1].y) };
                    }
                    slice.turns = (int) x["turns"] & 3;
                    slice.flipX = x["flipX"];
                    slice.flipY = x["flipY"];
                    if (const auto c = pointsFromVar (x["corners"], 4); c.size() == 4)
                    {
                        std::array<MapPoint, 4> corners { c[0], c[1], c[2], c[3] };
                        if (mapping::isConvex (corners)) slice.corners = corners;
                    }
                    slice.keystoneX = number (x, "keystoneX", 0.0f, -1.0f, 1.0f);
                    slice.keystoneY = number (x, "keystoneY", 0.0f, -1.0f, 1.0f);
                    slice.columns = juce::jlimit (1, MappingSlice::maxCells, (int) x.getProperty ("columns", 1));
                    slice.rows = juce::jlimit (1, MappingSlice::maxCells, (int) x.getProperty ("rows", 1));
                    slice.grid = pointsFromVar (x["grid"], (slice.columns + 1) * (slice.rows + 1));
                    if (slice.grid.size() != (size_t) ((slice.columns + 1) * (slice.rows + 1)))
                    {
                        slice.grid.clear();
                        slice.columns = slice.rows = 1;
                    }
                    slice.smooth = x.getProperty ("smooth", true);
                    if (const auto* b = x["blend"].getArray(); b != nullptr && b->size() == 4)
                        for (int i = 0; i < 4; ++i)
                            if (const double d = (*b)[i]; std::isfinite (d)) slice.blend[(size_t) i] = (float) juce::jlimit (0.0, 0.5, d);
                    slice.gamma = number (x, "gamma", 2.2f, 1.0f, 4.0f);
                    slice.brightness = number (x, "brightness", 1.0f, 0.0f, 2.0f);
                    slice.red = number (x, "red", 1.0f, 0.0f, 1.0f);
                    slice.green = number (x, "green", 1.0f, 0.0f, 1.0f);
                    slice.blue = number (x, "blue", 1.0f, 0.0f, 1.0f);
                    screen.slices.push_back (std::move (slice));
                }
            if (const auto* masks = s["masks"].getArray())
                for (auto& x : *masks)
                {
                    MappingMask mask { x["name"].toString(), x.getProperty ("enabled", true), x["showInside"], number (x, "feather", 0.0f, 0.0f, 0.2f), pointsFromVar (x["points"], maxMaskPoints) };
                    if (mask.points.size() >= 3 && (int) screen.masks.size() < maxMasks) screen.masks.push_back (std::move (mask));
                }
            m.screens.push_back (std::move (screen));
        }
    if (m.screens.empty())
        m.screens.emplace_back();
    return m;
}

//==============================================================================
namespace mapping
{
bool isConvex (const std::array<MapPoint, 4>& c)
{
    // Im Uhrzeigersinn (y nach unten) und nicht zu flach, sonst kippt die Perspektive um.
    for (size_t i = 0; i < 4; ++i)
    {
        const auto a = c[(i + 1) % 4] - c[i], b = c[(i + 2) % 4] - c[(i + 1) % 4];
        if (a.x * b.y - a.y * b.x < 1.0e-5f)
            return false;
    }
    return true;
}

MappingSlice fittedSlice (float canvas, float screen)
{
    MappingSlice s;
    const float w = juce::jmin (1.0f, canvas / screen), h = juce::jmin (1.0f, screen / canvas), x = (1.0f - w) * 0.5f, y = (1.0f - h) * 0.5f;
    s.corners = { MapPoint { x, y }, { x + w, y }, { x + w, y + h }, { x, y + h } };
    return s;
}

float blendRamp (float x, float gamma) noexcept
{
    x = juce::jlimit (0.0f, 1.0f, x);
    const float light = x < 0.5f ? 2.0f * x * x : 1.0f - 2.0f * (1.0f - x) * (1.0f - x);
    return std::pow (light, 1.0f / gamma);
}

void spreadAcross (std::vector<MappingScreen>& screens, float overlap)
{
    const int n = (int) screens.size();
    const float width = 1.0f / ((float) n - (float) (n - 1) * overlap);
    for (int i = 0; i < n; ++i)
    {
        MappingSlice s;
        s.name = "Projektor " + juce::String (i + 1);
        const float x = (float) i * width * (1.0f - overlap);
        s.crop = { x, 0.0f, juce::jmin (width, 1.0f - x), 1.0f };
        s.blend = { i > 0 ? overlap : 0.0f, 0.0f, i < n - 1 ? overlap : 0.0f, 0.0f };
        screens[(size_t) i].slices = { s };
    }
}

juce::StringArray patternNames()
{
    return { "Kein Testbild", "Gitter", T8 ("Flächen benennen"), T8 ("Weiß"), "Farbbalken", "Grauverlauf", "Schachbrett" };
}
}
}
