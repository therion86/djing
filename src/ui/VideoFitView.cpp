#include "VideoFitView.h"
#include "Theme.h"
#include "core/ControlCatalog.h"
#include "core/Text.h"
#include "library/MusicLibrary.h"

namespace dj
{
VideoFitView::VideoFitView (AudioServices& a, std::int64_t id) : audio (a), track (id)
{
    if (auto* t = audio.library.find (id))
    {
        song = t->file();
        length = juce::jmax (1.0, t->duration);
    }
    to = length;
    play.onClick = [this]
    {
        if (const int d = findDeck(); d >= 0) return audio.controls.get (deckId (d, "play")).toggle();
        for (int d = 0; d < 2; ++d)
            if (! audio.controls.get (deckId (d, "play")).isOn()) return audio.loader.load (d, song);
    };
    automatic.onClick = [this] { if (onAutomatic) onAutomatic(); };
    whole.onClick = [this] { show (0.0, length); };
    automatic.setTooltip (T8 ("Vergleicht die Tonspuren und stellt Einsatz, Tempo und Schnitte ein"));
    for (auto* b : { &play, &automatic, &whole })
    {
        b->setWantsKeyboardFocus (false);
        addAndMakeVisible (b);
    }
    startTimerHz (30);
}

VideoFitView::~VideoFitView() { audio.video.getEngine().setCheckDeck (-1); }

int VideoFitView::findDeck() const
{
    for (int d = 0; d < numDecks; ++d)
        if (const auto t = audio.loader.getTrack (d); t != nullptr && t->libraryId == track) return d;
    return -1;
}

void VideoFitView::setVideo (const SongVideo& v, int i)
{
    video = v;
    index = i;
    if (v.file != peaksOf)
    {
        peaksOf = v.file;
        videoPeaks.clear();
        if (isVideoFile (v.file))
            audio.video.readPeaks (song, v.file, [safe = SafePointer<VideoFitView> (this), file = v.file] (VideoManager::Peaks a, VideoManager::Peaks b)
            {
                if (safe == nullptr || safe->peaksOf != file) return;
                safe->songPeaks = std::move (a);
                safe->videoPeaks = std::move (b);
                safe->repaint();
            });
    }
    repaint();
}

void VideoFitView::timerCallback()
{
    const int d = findDeck();
    const bool usable = isVisualFile (video.file);
    audio.video.getEngine().setCheckDeck (isShowing() && usable ? d : -1);
    play.setButtonText (d < 0 ? juce::String ("Auf ein Deck laden") : audio.controls.get (deckId (d, "play")).isOn() ? "Deck " + deckLetter (d) + " anhalten" : "Deck " + deckLetter (d) + " abspielen");
    automatic.setEnabled (isVideoFile (video.file) && ! audio.video.isFitting (song, video.file));
    double now = -1.0;
    if (d >= 0)
    {
        if (usable) audio.video.showVideo (d, index);
        const auto p = audio.engine.deck (d).getPosition();
        now = p.frame / juce::jmax (1.0, p.trackRate);
        const auto s = audio.video.getEngine().getStatus();
        image = s.previewDeck == d ? s.preview : juce::Image();
        // Gezoomt läuft die Anzeige mit
        if (p.framesPerSecond > 1.0 && drag == Drag::none && to - from < length - 0.01) show (now - (to - from) * 0.5, now + (to - from) * 0.5);
    }
    else image = {};
    position = now;
    repaint();
}

void VideoFitView::show (double a, double b)
{
    const double span = juce::jlimit (juce::jmin (3.0, length), length, b - a);
    from = juce::jlimit (0.0, length - span, a);
    to = from + span;
    repaint();
}

void VideoFitView::resized()
{
    auto area = getLocalBounds();
    auto waves = area.removeFromBottom (juce::jlimit (96, 190, area.getHeight() / 2));
    waves.removeFromTop (22);
    songLane = waves.removeFromTop (waves.getHeight() / 2 - 1);
    waves.removeFromTop (2);
    videoLane = waves;
    picture = area.removeFromLeft (juce::jmin (area.getHeight() * 16 / 9, area.getWidth() / 2));
    area.removeFromLeft (10);
    auto row = area.removeFromTop (26);
    play.setBounds (row.removeFromLeft (150));
    row.removeFromLeft (6);
    automatic.setBounds (row.removeFromLeft (170));
    row.removeFromLeft (6);
    whole.setBounds (row.removeFromLeft (110));
    area.removeFromTop (6);
    info = area;
}

juce::String VideoFitView::describe() const
{
    if (video.file == juce::File()) return T8 ("Oben ein Video hinzufügen.");
    juce::StringArray lines;
    const auto percent = juce::String (std::abs (video.speed - 1.0) * 100.0, 2).replaceCharacter ('.', ',') + " % ";
    const auto fit = std::abs (video.speed - 1.0) < 0.0001 ? T8 ("läuft im Originaltempo") : T8 ("läuft ") + percent + (video.speed > 1.0 ? "schneller" : "langsamer") + T8 (" als in der Datei");
    if (audio.video.isFitting (song, video.file))          lines.add (T8 ("Djing vergleicht gerade die Tonspuren ..."));
    else if (video.fit == SongVideo::Fit::automatic)       lines.add ("Automatisch angepasst: Das Video " + fit + (video.cuts.empty() ? juce::String (".") : ", " + juce::String (video.cuts.size()) + (video.cuts.size() == 1 ? " Schnitt." : " Schnitte.")));
    else if (video.fit == SongVideo::Fit::none)            lines.add (T8 ("Der Song wurde im Ton des Videos nicht wiedergefunden (andere Aufnahme oder kein Ton). Bitte von Hand schieben."));
    else                                                   lines.add ("Von Hand eingestellt: Das Video " + fit + ".");
    if (! audio.controls.get ("video.sync").isOn())        lines.add (T8 ("Achtung: SYNC ist aus, das Video läuft frei."));
    lines.add (T8 ("Passt alles, liegen die Ausschläge beider Spuren übereinander."));
    lines.add (T8 ("Unten: Klick in die Songspur springt, Mausrad zoomt. Videospur ziehen verschiebt das Video, mit Umschalt nur den Teil zwischen zwei Schnitten. Rechtsklick setzt oder löscht Schnitte."));
    return lines.joinIntoString ("\n");
}

void VideoFitView::drawLane (juce::Graphics& g, juce::Rectangle<int> lane, juce::Colour colour, bool isVideo) const
{
    g.setColour (colours::sunken);
    g.fillRect (lane);
    const auto& peaks = isVideo ? videoPeaks : songPeaks;
    const float middle = (float) lane.getCentreY(), half = (float) lane.getHeight() * 0.5f - 2.0f;
    juce::RectangleList<float> bars;
    for (int x = lane.getX(); x < lane.getRight() && ! peaks.empty(); ++x)
    {
        double a = timeAt ((float) x), b = timeAt ((float) x + 1.0f);
        if (isVideo)
        {
            const auto start = videosync::forSong (video, a);
            if (! start.visible) continue;
            b = start.seconds + (b - a) * video.speed;
            a = start.seconds;
        }
        std::uint8_t peak = 0;
        for (int i = (int) (a * 100.0), end = juce::jmax (i + 1, (int) (b * 100.0)); i < end && i < (int) peaks.size(); ++i) peak = juce::jmax (peak, peaks[(size_t) i]);
        if (peak > 0) bars.addWithoutMerging ({ (float) x, middle - half * peak / 255.0f, 1.0f, half * peak / 127.5f });
    }
    g.setColour (colour);
    g.fillRectList (bars);
    g.setColour (colours::text);
    g.setFont (uiFont (12.0f, true));
    g.drawText (isVideo ? "VIDEO" : "SONG", lane.reduced (6, 2), juce::Justification::topLeft);
    if (peaks.empty() && isVideoFile (video.file))
    {
        g.setColour (colours::dimText);
        g.setFont (uiFont (13.0f));
        g.drawText (songPeaks.empty() ? T8 ("Tonspur wird gelesen ...") : T8 ("Das Video hat keine lesbare Tonspur"), lane, juce::Justification::centred);
    }
}

void VideoFitView::paint (juce::Graphics& g)
{
    g.setColour (juce::Colours::black);
    g.fillRect (picture);
    if (image.isValid()) g.drawImage (image, picture.toFloat(), juce::RectanglePlacement::centred);
    else                 drawEmptyHint (g, picture, findDeck() < 0 ? T8 ("Song auf ein Deck laden, um das Bild zu sehen") : T8 ("Kein Bild an dieser Stelle"));
    g.setColour (colours::text);
    g.setFont (uiFont (13.0f));
    g.drawFittedText (describe(), info, juce::Justification::topLeft, 9, 1.0f);

    // Zeitleiste
    const double span = to - from;
    double step = 1.0;
    for (double s : { 1.0, 2.0, 5.0, 10.0, 30.0, 60.0, 120.0 }) { step = s; if (span / s <= 14.0) break; }
    g.setFont (uiFont (12.0f));
    for (double t = std::ceil (from / step) * step; t < to; t += step)
    {
        const float x = xAt (t);
        g.setColour (colours::outline);
        g.fillRect (x, (float) songLane.getY() - 5.0f, 1.0f, 5.0f);
        g.setColour (colours::dimText);
        g.drawText (juce::String ((int) t / 60) + ":" + juce::String ((int) t % 60).paddedLeft ('0', 2), (int) x - 24, songLane.getY() - 20, 48, 14, juce::Justification::centred);
    }

    const auto clip = songLane.getUnion (videoLane);
    drawLane (g, songLane, colours::accent, false);
    drawLane (g, videoLane, colours::warning.withAlpha (0.85f), true);
    const juce::Graphics::ScopedSaveState state (g);
    g.reduceClipRegion (clip);
    g.setColour (juce::Colours::white.withAlpha (0.8f));
    for (auto& c : video.cuts)
        for (int y = videoLane.getY(); y < videoLane.getBottom(); y += 8) g.fillRect (xAt (c.song), (float) y, 1.5f, 5.0f);
    if (position >= 0.0)
    {
        g.setColour (juce::Colours::red);
        g.fillRect (xAt (position) - 1.0f, (float) clip.getY(), 2.0f, (float) clip.getHeight());
    }
}

void VideoFitView::mouseDown (const juce::MouseEvent& e)
{
    drag = Drag::none;
    dragFrom = timeAt (e.position.x);
    if (videoLane.contains (e.getPosition()) && video.file != juce::File())
    {
        if (e.mods.isPopupMenu()) return showMenu (dragFrom);
        dragged = video;
        part = -1;
        for (int i = 0; i < (int) video.cuts.size(); ++i)
            if (video.cuts[(size_t) i].song <= dragFrom) part = i;
        drag = e.mods.isShiftDown() ? Drag::shiftPart : Drag::shiftAll;
    }
    else if (songLane.contains (e.getPosition()) && ! e.mods.isPopupMenu())
        drag = Drag::pan;
}

void VideoFitView::mouseDrag (const juce::MouseEvent& e)
{
    const double moved = e.getDistanceFromDragStartX() * (to - from) / juce::jmax (1, songLane.getWidth());
    if (drag == Drag::pan)
    {
        const double by = dragFrom - timeAt (e.position.x);
        if (e.mouseWasDraggedSinceMouseDown()) show (from + by, to + by);
        return;
    }
    if (drag == Drag::none || ! e.mouseWasDraggedSinceMouseDown()) return;
    video = dragged;
    if (drag == Drag::shiftAll || part < 0) video.offset += moved;
    for (int i = 0; i < (int) video.cuts.size(); ++i)
        if (drag == Drag::shiftAll || i == part) video.cuts[(size_t) i].video -= moved * video.speed;
    video.fit = SongVideo::Fit::manual;
    if (onChange) onChange (video, false);
    repaint();
}

void VideoFitView::mouseUp (const juce::MouseEvent& e)
{
    const auto was = std::exchange (drag, Drag::none);
    if (was == Drag::pan && ! e.mouseWasDraggedSinceMouseDown())
    {
        if (const int d = findDeck(); d >= 0)
            audio.engine.deck (d).seek (juce::jlimit (0.0, length, dragFrom) * audio.loader.getTrack (d)->sampleRate);
    }
    else if ((was == Drag::shiftAll || was == Drag::shiftPart) && e.mouseWasDraggedSinceMouseDown() && onChange)
        onChange (video, true);
}

void VideoFitView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    const double t = timeAt (e.position.x), factor = std::pow (0.6, juce::jlimit (-1.0, 1.0, (double) w.deltaY * 4.0));
    const double span = juce::jlimit (juce::jmin (3.0, length), length, (to - from) * factor), share = (t - from) / (to - from);
    show (t - span * share, t + span * (1.0 - share));
}

void VideoFitView::showMenu (double time)
{
    int current = -1;
    for (int i = 0; i < (int) video.cuts.size(); ++i)
        if (video.cuts[(size_t) i].song <= time) current = i;
    const auto change = [safe = SafePointer<VideoFitView> (this)] (const std::function<void (SongVideo&)>& f)
    {
        if (safe == nullptr) return;
        f (safe->video);
        safe->video.fit = SongVideo::Fit::manual;
        if (safe->onChange) safe->onChange (safe->video, true);
        safe->repaint();
    };
    juce::PopupMenu m;
    m.addItem ("Schnitt hier setzen", [change, time]
    {
        change ([time] (SongVideo& v)
        {
            v.cuts.push_back ({ time, videosync::forSong (v, time).seconds });
            std::sort (v.cuts.begin(), v.cuts.end(), [] (auto& a, auto& b) { return a.song < b.song; });
        });
    });
    m.addItem (T8 ("Letzten Schnitt davor löschen"), current >= 0, false, [change, current] { change ([current] (SongVideo& v) { if (current < (int) v.cuts.size()) v.cuts.erase (v.cuts.begin() + current); }); });
    m.addItem (T8 ("Alle Schnitte löschen"), ! video.cuts.empty(), false, [change] { change ([] (SongVideo& v) { v.cuts.clear(); }); });
    m.showMenuAsync ({});
}
}
