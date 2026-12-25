#include "VideoPanel.h"
#include "MappingEditor.h"
#include "Theme.h"
#include "VideoDialogs.h"

namespace dj
{
VideoPanel::VideoPanel (ControlRegistry& r, AudioServices& a)
    : registry (r), audio (a), video (a.video), output (r, "video.output", "OUT", juce::Colours::red.brighter (0.2f)), titles (r, "video.titles", "TITEL", colours::accent),
      autofade (r, "video.autofade", "AUTO", colours::accent), sync (r, "video.sync", "SYNC", colours::accent), quantize (r, "video.quantize", "BEAT", colours::accent),
      link (r, "video.crossfader.link", "LINK", colours::accent), strobe (r, "video.strobe", "STROBO", colours::warning), blackout (r, "video.blackout", "BLACKOUT", juce::Colours::red),
      crossfader (r, "video.crossfader", {}, colours::accent, BoundSlider::Style::horizontal), master (r, "video.master", {}, colours::accent, BoundSlider::Style::horizontal)
{
    for (int l = 0; l <= numVideoLayers; ++l)
    {
        auto& row = rows[(size_t) l];
        row.name.setButtonText (l == 0 ? juce::String ("SONG") : juce::String (l));
        row.name.setTooltip (T8 ("Bild, Farbe, Effekt, Maske und Übergang einstellen"));
        row.name.setWantsKeyboardFocus (false);
        row.name.onClick = [this, l] { showInspector (l); };
        row.opacity = std::make_unique<BoundSlider> (r, videoId (l, "opacity"), juce::String(), colours::accent, BoundSlider::Style::knob);
        addAndMakeVisible (row.name);
        addAndMakeVisible (*row.opacity);
        if (l > 0)
            addAndMakeVisible (*(row.clear = std::make_unique<BoundButton> (r, videoId (l, "clear"), "X", colours::accent)));
    }
    map.setTooltip (T8 ("Projektionsmapping: Ausgänge, Flächen, Verzerrung und Masken einrichten"));
    map.setWantsKeyboardFocus (false);
    map.onClick = [this] { showMappingEditor (registry, video, this); };
    addAndMakeVisible (map);
    strobe.onRightClick = [this] { showStrobeMenu(); };
    for (auto* child : std::initializer_list<juce::Component*> { &output, &titles, &autofade, &sync, &quantize, &link, &strobe, &blackout, &crossfader, &master })
        addAndMakeVisible (child);
    video.addChangeListener (this);
    startTimerHz (20);
}

VideoPanel::~VideoPanel()
{
    closeMappingEditor();
    video.removeChangeListener (this);
    video.getEngine().setPreviewVisible (false);
}

void VideoPanel::timerCallback()
{
    const bool showing = isShowing() || alwaysActive;
    video.getEngine().setPreviewVisible (showing);
    if (showing)
        update();
}

void VideoPanel::update()
{
    status = video.getEngine().getStatus();
    repaint();
}

void VideoPanel::resized()
{
    auto area = getLocalBounds().reduced (6, 4);
    auto header = area.removeFromTop (20);
    area.removeFromTop (3);
    header.removeFromLeft (42);
    for (auto* b : { &output, &titles, &quantize, &sync, &autofade })
    {
        b->setBounds (header.removeFromRight (45));
        header.removeFromRight (3);
    }
    map.setVisible (header.getWidth() >= 45);
    map.setBounds (header.removeFromRight (45));
    auto bottom = area.removeFromBottom (24);
    area.removeFromBottom (4);
    blackout.setBounds (bottom.removeFromRight (72));
    bottom.removeFromRight (3);
    strobe.setBounds (bottom.removeFromRight (56));
    bottom.removeFromRight (3);
    link.setBounds (bottom.removeFromRight (40));
    bottom.removeFromRight (6);
    master.setVisible (bottom.getWidth() > 260);
    if (master.isVisible())
    {
        master.setBounds (bottom.removeFromRight (bottom.getWidth() / 3).withTrimmedLeft (44));
    }
    crossfader.setBounds (bottom);

    auto monitors = area.removeFromRight (juce::jmin (area.getWidth() / 3, area.getHeight() * 8 / 9));
    previewArea = monitors.removeFromTop (monitors.getHeight() / 2 - 2);
    liveArea = monitors.withTrimmedTop (4);
    area.removeFromRight (6);

    auto side = area.removeFromLeft (area.getWidth() > 260 ? 86 : 66);
    matrix = area;
    const bool wide = side.getWidth() > 80;
    for (int l = 0; l <= numVideoLayers; ++l)
    {
        auto r = side.withTop (side.getY() + side.getHeight() * l / (numVideoLayers + 1)).withBottom (side.getY() + side.getHeight() * (l + 1) / (numVideoLayers + 1)).reduced (0, 1);
        rows[(size_t) l].name.setBounds (r.removeFromLeft (wide ? 38 : 24).withSizeKeepingCentre (wide ? 36 : 23, juce::jmin (26, r.getHeight())));
        if (l > 0)
            rows[(size_t) l].clear->setBounds (r.removeFromRight (16).withSizeKeepingCentre (15, juce::jmin (22, r.getHeight())));
        else
            r.removeFromRight (16);
        rows[(size_t) l].opacity->setBounds (r.withSizeKeepingCentre (juce::jmin (28, r.getWidth()), juce::jmin (28, r.getHeight())));
        rows[0].name.setButtonText (wide ? "SONG" : "S");
    }
}

juce::Rectangle<int> VideoPanel::cellBounds (Cell c) const
{
    const int columns = c.row == 0 ? numDecks + 1 : numClipColumns, count = numVideoLayers + 1;
    return juce::Rectangle<int>::leftTopRightBottom (matrix.getX() + matrix.getWidth() * c.column / columns, matrix.getY() + matrix.getHeight() * c.row / count,
                                                     matrix.getX() + matrix.getWidth() * (c.column + 1) / columns, matrix.getY() + matrix.getHeight() * (c.row + 1) / count).reduced (1);
}

VideoPanel::Cell VideoPanel::cellAt (juce::Point<int> p) const
{
    if (! matrix.contains (p) || matrix.isEmpty())
        return {};
    const int row = juce::jmin (numVideoLayers, (p.y - matrix.getY()) * (numVideoLayers + 1) / matrix.getHeight());
    const int columns = row == 0 ? numDecks + 1 : numClipColumns;
    return { row, juce::jmin (columns - 1, (p.x - matrix.getX()) * columns / matrix.getWidth()) };
}

juce::File VideoPanel::fileOf (Cell c) const
{
    if (c.row > 0)             return video.getClip (c.row - 1, c.column).file;
    if (c.row < 0)             return {};
    if (c.column == numDecks)  return video.getFallback();
    const auto& videos = video.getDeckState (c.column).videos;
    const int index = status.deckIndex[(size_t) c.column];
    return videos.empty() ? juce::File() : videos[(size_t) juce::jlimit (0, (int) videos.size() - 1, index)].file;
}

//==============================================================================
void VideoPanel::paintCell (juce::Graphics& g, Cell c)
{
    const auto r = cellBounds (c);
    const auto file = fileOf (c);
    g.setColour (colours::sunken);
    g.fillRect (r);
    if (file != juce::File())
        if (const auto image = video.getThumbnail (file); image.isValid())
        {
            const juce::Graphics::ScopedSaveState state (g);
            g.reduceClipRegion (r);
            g.drawImage (image, r.toFloat(), juce::RectanglePlacement::centred | juce::RectanglePlacement::fillDestination);
        }

    bool active = false, waiting = false;
    juce::String label = file.getFileNameWithoutExtension(), badge;
    auto frame = colours::accent;
    if (c.row > 0)
    {
        active = status.active[(size_t) c.row - 1] == c.column;
        waiting = status.waiting[(size_t) c.row - 1] == c.column;
        if (const auto clip = video.getClip (c.row - 1, c.column); clip.beats > 0) badge = juce::String (clip.beats) + "B";
    }
    else if (c.column == numDecks)
    {
        if (file == juce::File()) label = "Ersatz: schwarz";
        badge = "ERSATZ";
    }
    else
    {
        const auto& s = video.getDeckState (c.column);
        active = status.songDeck == c.column;
        frame = deckColour (c.column);
        badge = deckLetter (c.column);
        if (s.videos.size() > 1) badge << "  " << juce::jmax (1, status.deckIndex[(size_t) c.column] + 1) << "/" << (int) s.videos.size();
        if (s.origin == VideoManager::Origin::override_) badge << "  MANUELL";
        if (s.videos.empty()) label = s.searching ? "sucht ..." : audio.loader.getTrack (c.column) == nullptr ? juce::String() : juce::String ("kein Video");
    }

    if (r.getHeight() >= 30 && r.getWidth() >= 40 && label.isNotEmpty())
    {
        auto text = r.withTop (r.getBottom() - 14);
        g.setColour (juce::Colours::black.withAlpha (0.65f));
        g.fillRect (text);
        g.setColour (video.isBroken (file) ? juce::Colour (0xffe06666) : colours::text);
        g.setFont (uiFont (11.0f));
        g.drawText (label, text.reduced (3, 0), juce::Justification::centredLeft, true);
    }
    if (badge.isNotEmpty() && r.getWidth() >= 14)
    {
        const auto font = uiFont (11.0f, true);
        const auto box = r.withHeight (14).withWidth (juce::jmin (r.getWidth(), juce::GlyphArrangement::getStringWidthInt (font, badge) + 8));
        g.setColour (juce::Colours::black.withAlpha (0.65f));
        g.fillRect (box);
        g.setColour (c.row == 0 && c.column < numDecks ? frame : colours::text);
        g.setFont (font);
        g.drawText (badge, box, juce::Justification::centred);
    }
    const bool hovered = hover == c;
    g.setColour (hovered ? colours::warning : active ? frame : waiting ? colours::warning : colours::outline);
    g.drawRect (r, hovered || active || waiting ? 2 : 1);
    if (const auto learn = registry.getLearnMode(); learn != nullptr && c.row > 0)
        drawLearnFrame (g, r, learn->state (registry.get (clipId (c.row - 1, c.column))));
}

void VideoPanel::paint (juce::Graphics& g)
{
    drawPanel (g, getLocalBounds(), "VIDEO");
    for (int column = 0; column <= numDecks; ++column)
        paintCell (g, { 0, column });
    for (int row = 1; row <= numVideoLayers; ++row)
        for (int column = 0; column < numClipColumns; ++column)
            paintCell (g, { row, column });

    const auto screen = [&g] (juce::Rectangle<int> box, const juce::Image& image, const juce::String& name, juce::Colour frame)
    {
        g.setColour (juce::Colours::black);
        g.fillRect (box);
        if (image.isValid())
            g.drawImage (image, box.toFloat(), juce::RectanglePlacement::centred);
        g.setColour (frame);
        g.drawRect (box);
        g.setFont (uiFont (11.0f, true));
        const auto font = uiFont (11.0f, true);
        const auto tag = box.withHeight (14).withWidth (juce::jmin (box.getWidth(), juce::GlyphArrangement::getStringWidthInt (font, name) + 8));
        g.setColour (juce::Colours::black.withAlpha (0.65f));
        g.fillRect (tag);
        g.setColour (colours::text);
        g.drawText (name, tag, juce::Justification::centred);
    };
    const auto file = video.getPreview();
    screen (previewArea, status.preview, file != juce::File() ? "VORSCHAU: " + file.getFileName() : status.previewDeck >= 0 ? "VORSCHAU DECK " + deckLetter (status.previewDeck) : juce::String ("VORSCHAU"), colours::outline);
    screen (liveArea, status.live, status.output ? "LIVE " + juce::String (juce::roundToInt (status.fps)) + " fps" : juce::String ("LIVE (Ausgabe aus)"), status.output ? juce::Colours::red : colours::outline);

    if (master.isVisible())
    {
        g.setColour (colours::dimText);
        g.setFont (uiFont (11.0f));
        g.drawText ("Master", master.getBounds().withX (master.getX() - 40).withWidth (38), juce::Justification::centredRight);
    }
}

//==============================================================================
void VideoPanel::mouseDown (const juce::MouseEvent& e)
{
    dragging = false;
    pressed = {};
    const auto c = cellAt (e.getPosition());
    if (c.row < 0)
    {
        if (previewArea.contains (e.getPosition())) video.setPreview ({});
        return;
    }
    if (const auto learn = registry.getLearnMode(); learn != nullptr)
    {
        if (c.row > 0) { learn->select (registry.get (clipId (c.row - 1, c.column))); repaint(); }
        return;
    }
    if (e.mods.isPopupMenu() || c.row == 0)
        return showMenu (c);
    if (fileOf (c) == juce::File())
        return chooseFiles (c);
    pressed = c;            // Start erst beim Loslassen, damit Ziehen keinen Clip auslöst
}

void VideoPanel::mouseDrag (const juce::MouseEvent& e)
{
    if (pressed.row > 0 && ! dragging && e.getDistanceFromDragStart() > 6)
        if (auto* container = juce::DragAndDropContainer::findParentDragContainerFor (this))
        {
            dragging = true;
            const auto thumb = video.getThumbnail (fileOf (pressed));
            container->startDragging ("clip:" + juce::String (pressed.row - 1) + ":" + juce::String (pressed.column), this,
                                      juce::ScaledImage (thumb.isValid() ? thumb.rescaled (96, 54) : juce::Image (juce::Image::ARGB, 96, 54, true)));
        }
}

void VideoPanel::mouseUp (const juce::MouseEvent&)
{
    if (pressed.row > 0 && ! dragging)
    {
        auto& control = registry.get (clipId (pressed.row - 1, pressed.column));
        control.set (1.0);
        registry.dispatchChanges();
        control.set (0.0);
    }
    pressed = {};
}

bool VideoPanel::isInterestedInFileDrag (const juce::StringArray& files)
{
    return std::any_of (files.begin(), files.end(), [] (auto& f) { return isVisualFile (juce::File (f)); });
}

void VideoPanel::filesDropped (const juce::StringArray& paths, int x, int y)
{
    juce::Array<juce::File> files;
    for (auto& p : paths) files.add (juce::File (p));
    setHover ({});
    putFiles (cellAt ({ x, y }), files);
}

void VideoPanel::itemDropped (const SourceDetails& d)
{
    setHover ({});
    const auto parts = juce::StringArray::fromTokens (d.description.toString(), ":", {});
    const Cell from { parts[1].getIntValue() + 1, parts[2].getIntValue() }, to = cellAt (d.localPosition);
    if (to.row > 0 && ! (to == from)) video.swapClips (from.row - 1, from.column, to.row - 1, to.column);
    else if (to.row == 0)             putFiles (to, { fileOf (from) });
    else if (previewArea.contains (d.localPosition)) video.setPreview (fileOf (from));
}

void VideoPanel::putFiles (Cell c, const juce::Array<juce::File>& files)
{
    if (c.row < 0 || files.isEmpty()) return;
    if (c.row > 0)                    video.setClips (c.row - 1, c.column, files);
    else if (c.column < numDecks)     video.assignToDeck (c.column, files[0]);
    else if (isVisualFile (files[0])) video.setFallback (files[0]);
}

void VideoPanel::chooseFiles (Cell c)
{
    const auto current = fileOf (c);
    chooser = std::make_unique<juce::FileChooser> (T8 ("Video oder Bild wählen"), current != juce::File() ? current : juce::File::getSpecialLocation (juce::File::userMoviesDirectory),
                                                   "*.mp4;*.m4v;*.mov;*.wmv;*.avi;*.mkv;*.webm;*.jpg;*.jpeg;*.png;*.bmp;*.gif");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | (c.row > 0 ? juce::FileBrowserComponent::canSelectMultipleItems : 0),
                          [this, c] (const juce::FileChooser& f) { if (! f.getResults().isEmpty()) putFiles (c, f.getResults()); });
}

void VideoPanel::showMenu (Cell c)
{
    const auto file = fileOf (c);
    const bool any = file != juce::File();
    juce::PopupMenu m;
    m.addItem ("In der Vorschau zeigen", any, false, [this, file] { video.setPreview (file); });
    if (c.row > 0)
    {
        m.addItem (T8 ("Datei wählen ..."), [this, c] { chooseFiles (c); });
        m.addItem ("Tempo, Schleife, Ausschnitt ...", any, false, [this, c]
        {
            juce::CallOutBox::launchAsynchronously (std::make_unique<ClipEditor> (video, c.row - 1, c.column), localAreaToGlobal (cellBounds (c)), nullptr);
        });
        m.addSeparator();
        m.addItem ("Zelle leeren", any, false, [this, c] { video.setClip (c.row - 1, c.column, {}); });
    }
    else if (c.column == numDecks)
    {
        m.addItem (T8 ("Hintergrund für Songs ohne Video wählen ..."), [this, c] { chooseFiles (c); });
        m.addItem ("Schwarz verwenden", any, false, [this] { video.setFallback ({}); });
    }
    else
    {
        const auto track = audio.loader.getTrack (c.column);
        const bool manual = video.getDeckState (c.column).origin == VideoManager::Origin::override_;
        m.addItem (T8 ("Video für diesen Song wählen ..."), track != nullptr, false, [this, c] { chooseFiles (c); });
        m.addItem (T8 ("Zurück zum Video des Songs"), manual, false, [this, c] { video.setOverride (c.column, {}); });
        m.addItem (T8 ("Dieses Video vom Song lösen"), any && video.getDeckState (c.column).origin == VideoManager::Origin::assigned, false, [this, c, file] { video.removeFromSong (c.column, file); });
        m.addSeparator();
        m.addItem ("Videos dieses Songs festlegen und anpassen ...", track != nullptr && track->libraryId != 0, false, [this, track] { showSongVideoEditor (audio, track->libraryId, this); });
        if (any && track != nullptr && track->libraryId != 0 && manual)
            m.addItem ("Dieses Video dem Song dauerhaft zuordnen und anpassen ...", [this, track, c] { video.keepOverride (c.column); showSongVideoEditor (audio, track->libraryId, this); });
    }
    m.showMenuAsync ({});
}

void VideoPanel::showInspector (int level)
{
    juce::CallOutBox::launchAsynchronously (std::make_unique<LayerInspector> (registry, level), rows[(size_t) level].name.getScreenBounds(), nullptr);
}

void VideoPanel::showStrobeMenu()
{
    juce::PopupMenu m;
    auto& rate = registry.get ("video.strobe.rate");
    const auto names = videonames::strobeRates();
    for (int i = 0; i < names.size(); ++i)
        m.addItem ("Blitz alle " + names[i], true, juce::roundToInt (rate.get()) == i, [&rate, i] { rate.set (i); });
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (strobe));
}
}
