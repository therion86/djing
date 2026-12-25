#include "WaveformView.h"
#include "Theme.h"

namespace dj
{
namespace
{
WaveColours waveColours = WaveColours::deck;      // nur im UI-Thread

/** Übereinanderliegende Bänder: Bass breit, Höhen innen. Bei Lautstärke statt der Bänder drei Stufen wie an einer Pegelanzeige. */
struct BandPainter
{
    explicit BandPainter (juce::Colour c)
    {
        if (waveColours == WaveColours::loudness)
            fill = { juce::Colour (0xffe5382e), juce::Colour (0xfff2c12e), juce::Colour (0xff35c46a) };
        else if (waveColours == WaveColours::bands)
            fill = { juce::Colour (0xffd8372f), juce::Colour (0xff3fbf5c), juce::Colour (0xff7fc4ff) };
        else
            fill = { c.withMultipliedBrightness (0.55f), c, juce::Colours::white.withAlpha (0.85f) };
    }

    void add (float x, float width, float centre, float half, WaveBin b)
    {
        std::array<float, 3> values { (float) juce::jmax (b.low, (std::uint8_t) (b.peak / 2)), b.mid * 0.8f, b.high * 0.7f };
        if (waveColours == WaveColours::loudness)
        {
            const float level = juce::jmax (values[0], values[1], values[2]);
            values = { level, juce::jmin (level, 0.8f * 255.0f), juce::jmin (level, 0.5f * 255.0f) };
        }
        for (size_t i = 0; i < 3; ++i)
            if (const float h = half * values[i] / 255.0f; h > 0.3f)
                rects[i].addWithoutMerging ({ x, centre - h, width, h * 2.0f });
    }

    void draw (juce::Graphics& g) const
    {
        for (size_t i = 0; i < 3; ++i)
        {
            g.setColour (fill[i]);
            g.fillRectList (rects[i]);
        }
    }

    std::array<juce::Colour, 3> fill;
    juce::RectangleList<float> rects[3];
};

WaveBin maxOf (const Track& t, int from, int to)
{
    WaveBin m;
    for (int i = juce::jmax (0, from), end = juce::jmin (to, t.binsReady()); i < end; ++i)
    {
        const auto b = t.bin (i);
        m = { juce::jmax (m.peak, b.peak), juce::jmax (m.low, b.low), juce::jmax (m.mid, b.mid), juce::jmax (m.high, b.high) };
    }
    return m;
}
}

void setWaveColours (WaveColours c) { waveColours = c; }

DeckView currentView (const DeckEngine::Position& p, const Track& t)
{
    const double age = juce::jlimit (0.0, 100.0, juce::Time::getMillisecondCounterHiRes() - p.timeMs);
    return { juce::jmin ((double) t.totalFrames(), p.frame + age * 0.001 * p.framesPerSecond), p.cueFrame, p.loopStart, p.loopEnd, p.loopActive >= 0.5, t.meta.revision.load() };
}

WaveformView::WaveformView (DeckEngine& e, juce::Colour c) : engine (e), colour (c) { setOpaque (true); }

void WaveformView::setTrack (std::shared_ptr<Track> t)
{
    track = std::move (t);
    bins = 0;
    repaint();
}

void WaveformView::update (const DeckView& v)
{
    const int ready = track != nullptr ? track->binsReady() : 0;
    if (v == view && ready == bins)
        return;
    view = v;
    bins = ready;
    repaint();
}

void WaveformView::setStretch (double s)
{
    if (std::abs (s - stretch) < 1.0e-9) return;
    stretch = s;
    repaint();
}

void WaveformView::setZoom (int z)
{
    zoom = juce::jlimit (0, (int) zooms.size() - 1, z);
    repaint();
}

void WaveformView::drawGrid (juce::Graphics& g, double position, double ppb) const
{
    const double bpm = track->meta.bpm.load(), beatBins = bpm > 0.0 ? 60.0 / bpm * Track::binsPerSecond : 0.0;
    if (beatBins <= 0.0)
        return;
    const double first = track->meta.firstBeat.load() * Track::binsPerSecond, middle = std::floor (getWidth() * 0.5);
    const int step = beatBins * ppb < 7.0 ? 4 : 1;      // eng gezoomt nur noch Taktanfänge
    const auto h = (float) getHeight();
    for (int beat = (int) std::floor ((position - middle / ppb - first) / beatBins / step) * step;; beat += step)
    {
        const double bin = first + beat * beatBins;
        const auto x = (float) (middle + (bin - position) * ppb);
        if (x > (float) getWidth())
            break;
        if (bin < -0.5)
            continue;
        const bool bar = beat % 4 == 0;
        g.setColour (juce::Colours::white.withAlpha (bar ? 0.55f : 0.22f));
        g.fillRect (x, 0.0f, 1.0f, h);
        if (bar && h > 30.0f)
        {
            g.fillRect (x - 2.0f, 0.0f, 5.0f, 3.0f);
            g.fillRect (x - 2.0f, h - 3.0f, 5.0f, 3.0f);
        }
    }
}

void WaveformView::paint (juce::Graphics& g)
{
    g.fillAll (colours::sunken);
    const float w = (float) getWidth(), h = (float) getHeight(), centre = h * 0.5f, middle = std::floor (w * 0.5f);

    if (track == nullptr)
    {
        g.setColour (colour.withAlpha (0.35f));
        g.fillRect (0.0f, centre, w, 1.0f);
        if (getHeight() > 60)
            drawEmptyHint (g, getLocalBounds().withTrimmedTop (getHeight() / 2), "Audiodatei hierher ziehen oder auf den Titel klicken");
        return;
    }

    const auto z = zooms[(size_t) zoom];
    const double ppb = pixelsPerBin(), binsPerFrame = Track::binsPerSecond / track->sampleRate, position = view.frame * binsPerFrame;
    const auto toX = [&] (double bin) { return middle + (float) ((bin - position) * ppb); };

    // Spalten liegen fest im Track-Raster, damit die Form beim Scrollen nicht flimmert.
    const float column = (float) (z.pixelsPerColumn * stretch), overlap = juce::approximatelyEqual (stretch, 1.0) ? 0.0f : 0.5f;   // krumme Breiten ließen sonst Fugen
    const int first = (int) std::floor ((position - middle / ppb) / z.binsPerColumn), count = (int) (w / column) + 2;
    BandPainter painter (colour);
    for (int c = juce::jmax (0, first); c < first + count; ++c)
        painter.add (toX (c * z.binsPerColumn), column + overlap, centre, centre - 2.0f,
                     maxOf (*track, c * z.binsPerColumn, (c + 1) * z.binsPerColumn));
    painter.draw (g);

    drawGrid (g, position, ppb);
    if (view.loopEnd > view.loopStart && view.loopStart >= 0.0)
    {
        const float x0 = juce::jmax (0.0f, toX (view.loopStart * binsPerFrame)), x1 = juce::jmin (w, toX (view.loopEnd * binsPerFrame));
        if (x1 > x0)
        {
            const auto c = view.loopActive ? colours::accent : colours::dimText;
            g.setColour (c.withAlpha (view.loopActive ? 0.25f : 0.12f));
            g.fillRect (x0, 0.0f, x1 - x0, h);
            g.setColour (c);
            g.drawRect (x0, 0.0f, x1 - x0, h, 1.0f);
        }
    }
    for (int i = 0; i < 8; ++i)
        if (const double cue = track->meta.hotCues[(size_t) i].load(); cue >= 0.0)
            if (const float x = toX (cue * Track::binsPerSecond); x > -16.0f && x < w)
            {
                g.setColour (hotCueColour (i));
                g.fillRect (x, 0.0f, 2.0f, h);
                g.fillRect (x, 0.0f, 13.0f, 13.0f);
                g.setColour (colours::background);
                g.setFont (uiFont (12.0f, true));
                g.drawText (juce::String (i + 1), juce::Rectangle<float> (x, 0.0f, 13.0f, 13.0f), juce::Justification::centred);
            }

    if (const float x = toX (view.cueFrame * binsPerFrame); x > -8.0f && x < w + 8.0f)
    {
        g.setColour (colours::warning);
        g.fillRect (x, 0.0f, 1.0f, h);
        juce::Path marker;
        marker.addTriangle (x - 5.0f, h, x + 6.0f, h, x + 0.5f, h - 8.0f);
        g.fillPath (marker);
    }
    g.setColour (juce::Colours::red);
    g.fillRect (middle - 1.0f, 0.0f, 2.0f, h);
}

void WaveformView::mouseDown (const juce::MouseEvent& e)
{
    if (track == nullptr || ! e.mods.isLeftButtonDown())
        return;
    scratching = true;
    dragStart = view.frame;
    engine.beginScratch (dragStart);
}

void WaveformView::mouseDrag (const juce::MouseEvent& e)
{
    if (scratching && track != nullptr)
        engine.scratchTo (juce::jlimit (0.0, (double) track->totalFrames(),
                                        dragStart - e.getDistanceFromDragStartX() / pixelsPerBin() / Track::binsPerSecond * track->sampleRate));
}

void WaveformView::mouseUp (const juce::MouseEvent&)
{
    if (std::exchange (scratching, false))
        engine.endScratch();
}

void WaveformView::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    const int z = juce::jlimit (0, (int) zooms.size() - 1, zoom + (wheel.deltaY > 0 ? -1 : 1));
    if (onZoom) onZoom (z);
    else setZoom (z);
}

OverviewView::OverviewView (DeckEngine& e, juce::Colour c) : engine (e), colour (c) { setOpaque (true); }

void OverviewView::setTrack (std::shared_ptr<Track> t)
{
    track = std::move (t);
    imageBins = -1;
    repaint();
}

void OverviewView::update (const DeckView& v)
{
    if (track == nullptr)
        return;
    auto still = v;
    still.frame = view.frame;
    const bool marksMoved = ! (still == view);
    view = v;

    // Nur neu zeichnen, wenn sich sichtbar etwas ändert.
    const int x = (int) (2.0 * getWidth() * view.frame / (double) juce::jmax ((std::int64_t) 1, track->totalFrames()));
    const int ready = track->binsReady();
    if (x != lastX || marksMoved || ready - imageBins > 60 * Track::binsPerSecond / 4 || (track->isComplete() && ready != imageBins))
    {
        lastX = x;
        repaint();
    }
}

void OverviewView::renderImage (float scale)
{
    const int w = juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)), h = juce::jmax (1, juce::roundToInt ((float) getHeight() * scale));
    const int ready = track->binsReady();
    if (image.getWidth() == w && image.getHeight() == h && imageColours == waveColours
        && (ready == imageBins || (! track->isComplete() && imageBins > 0 && ready - imageBins < 60 * Track::binsPerSecond / 4)))
        return;

    imageBins = ready;
    imageColours = waveColours;
    image = juce::Image (juce::Image::RGB, w, h, false);
    juce::Graphics g (image);
    g.fillAll (colours::sunken);
    const double binsPerPixel = track->lengthSeconds() * Track::binsPerSecond / w;
    BandPainter painter (colour);
    for (int x = 0; x < w; ++x)
        painter.add ((float) x, 1.0f, (float) h * 0.5f, (float) h * 0.5f - 1.0f,
                     maxOf (*track, (int) (x * binsPerPixel), juce::jmax ((int) (x * binsPerPixel) + 1, (int) ((x + 1) * binsPerPixel))));
    painter.draw (g);
}

void OverviewView::paint (juce::Graphics& g)
{
    if (track == nullptr)
    {
        g.fillAll (colours::sunken);
        return;
    }
    renderImage (g.getInternalContext().getPhysicalPixelScaleFactor());
    g.drawImage (image, getLocalBounds().toFloat());

    const float w = (float) getWidth(), h = (float) getHeight();
    const double total = (double) juce::jmax ((std::int64_t) 1, track->totalFrames());
    const float x = w * (float) juce::jmin (1.0, view.frame / total);
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillRect (0.0f, 0.0f, x, h);
    if (view.loopEnd > view.loopStart && view.loopStart >= 0.0)
    {
        g.setColour (colours::accent.withAlpha (view.loopActive ? 0.6f : 0.25f));
        g.fillRect (w * (float) (view.loopStart / total), 0.0f, juce::jmax (2.0f, w * (float) ((view.loopEnd - view.loopStart) / total)), h);
    }
    for (int i = 0; i < 8; ++i)
        if (const double cue = track->meta.hotCues[(size_t) i].load(); cue >= 0.0)
        {
            g.setColour (hotCueColour (i));
            g.fillRect (w * (float) (cue * track->sampleRate / total), 0.0f, 2.0f, h * 0.6f);
        }
    g.setColour (colours::warning);
    g.fillRect (w * (float) (view.cueFrame / total), h * 0.6f, 2.0f, h * 0.4f);
    g.setColour (juce::Colours::white);
    g.fillRect (juce::jmin (x, w - 2.0f), 0.0f, 2.0f, h);
}

void OverviewView::seekTo (const juce::MouseEvent& e)
{
    if (track != nullptr)
        engine.seek (juce::jlimit (0.0, 1.0, (double) e.x / juce::jmax (1, getWidth())) * (double) track->totalFrames());
}
}
