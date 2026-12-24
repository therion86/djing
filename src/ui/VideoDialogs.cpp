#include "VideoDialogs.h"
#include "Theme.h"
#include "library/MusicLibrary.h"

namespace dj
{
static const juce::String videoPattern ("*.mp4;*.m4v;*.mov;*.wmv;*.avi;*.mkv;*.webm;*.jpg;*.jpeg;*.png;*.bmp;*.gif");

LayerInspector::LayerInspector (ControlRegistry& r, int l) : registry (r), level (l)
{
    for (auto [what, label] : { std::pair { "scale", "Größe" }, { "x", "X" }, { "y", "Y" }, { "rotation", "Drehung" }, { "brightness", "Helligkeit" }, { "contrast", "Kontrast" },
                                { "saturation", "Sättigung" }, { "hue", "Farbton" }, { "fx.amount", "Stärke" }, { "mask.size", "Größe" }, { "mask.soft", "Kante" } })
        knobs.push_back (std::make_unique<BoundSlider> (r, videoId (l, what), T8 (label), colours::accent, BoundSlider::Style::knob));
    knobs.push_back (std::make_unique<BoundSlider> (r, l == 0 ? juce::String ("video.transition.time") : videoId (l, "fade"), "Zeit", colours::accent, BoundSlider::Style::knob));
    for (auto& k : knobs)
        addAndMakeVisible (*k);

    const auto choice = [&] (std::unique_ptr<BoundChoice>& c, const juce::String& id, const juce::StringArray& names) { addAndMakeVisible (*(c = std::make_unique<BoundChoice> (r, id, names))); };
    choice (blend, videoId (l, "blend"), videonames::blends());
    choice (effect, videoId (l, "fx"), videonames::effects());
    choice (mask, videoId (l, "mask"), videonames::masks());
    choice (transition, "video.transition", videonames::transitions());
    if (l == 0) choice (autoswitch, "video.autoswitch", videonames::autoswitch());
    else        choice (side, videoId (l, "side"), { "Crossfader links", "Ohne Crossfader", "Crossfader rechts" });

    const auto button = [&] (std::unique_ptr<BoundButton>& b, const juce::String& id, const juce::String& text) { addAndMakeVisible (*(b = std::make_unique<BoundButton> (r, id, text, colours::accent))); };
    button (fill, videoId (l, "fill"), T8 ("Füllen"));
    button (invert, videoId (l, "mask.invert"), "Umkehren");
    if (l == 0) button (next, "video.next", T8 ("Nächstes Video"));

    reset.setWantsKeyboardFocus (false);
    reset.onClick = [this]
    {
        for (auto& c : registry.all())
            if (c->spec.id.startsWith (level == 0 ? juce::String ("video.song.") : layerId (level - 1, {})) && c->spec.kind != ControlKind::trigger)
                c->set (c->spec.defaultValue);
    };
    addAndMakeVisible (reset);
    setSize (420, 318);
}

void LayerInspector::resized()
{
    auto area = getLocalBounds().reduced (10).withTrimmedTop (22);
    const auto knobsIn = [this] (juce::Rectangle<int> r, int from, int count)
    {
        const int w = r.getWidth() / count;
        for (int i = 0; i < count; ++i)
            knobs[(size_t) (from + i)]->setBounds (r.removeFromLeft (w).reduced (2, 0));
    };
    const auto row = [&area] (int h) { auto r = area.removeFromTop (h); area.removeFromTop (8); return r; };
    auto r = row (26);
    blend->setBounds (r.removeFromLeft (130));
    r.removeFromLeft (6);
    (level == 0 ? autoswitch : side)->setBounds (r.removeFromLeft (150));
    r.removeFromLeft (6);
    fill->setBounds (r);
    knobsIn (row (54), 0, 8);

    const auto line = [&] (juce::Component& box, int from, int count, juce::Component* extra)
    {
        auto x = row (46);
        box.setBounds (x.removeFromLeft (130).withSizeKeepingCentre (130, 26));
        x.removeFromLeft (6);
        knobsIn (x.removeFromLeft (52 * count), from, count);
        x.removeFromLeft (6);
        if (extra != nullptr) extra->setBounds (x.removeFromLeft (110).withSizeKeepingCentre (110, 24));
    };
    line (*effect, 8, 1, nullptr);
    line (*mask, 9, 2, invert.get());
    line (*transition, 11, 1, next.get());
    reset.setBounds (getLocalBounds().reduced (10).removeFromTop (20).removeFromRight (100));
}

void LayerInspector::paint (juce::Graphics& g)
{
    g.setColour (colours::text);
    g.setFont (uiFont (14.0f, true));
    g.drawText (level == 0 ? juce::String ("Songvideo") : "Layer " + juce::String (level), getLocalBounds().reduced (10).removeFromTop (20), juce::Justification::centredLeft);
}

//==============================================================================
static void setUpSeconds (juce::Slider& s, double min, double max, double value)
{
    s.setSliderStyle (juce::Slider::LinearHorizontal);
    s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 84, 22);
    s.setRange (min, juce::jmax (min + 0.1, max), 0.01);
    s.setTextValueSuffix (" s");
    s.setValue (value, juce::dontSendNotification);
    s.setColour (juce::Slider::thumbColourId, colours::accent);
}

ClipEditor::ClipEditor (VideoManager& v, int l, int c) : video (v), layer (l), column (c)
{
    const auto clip = video.getClip (l, c);
    loop.setToggleState (clip.loop, juce::dontSendNotification);
    beats.addItem ("Eigenes Tempo", 1);
    for (int b = 1; b <= 64; b *= 2)
        beats.addItem (juce::String (b) + (b == 1 ? " Beat" : " Beats") + " je Durchlauf", b + 1);
    beats.setSelectedId (clip.beats + 1, juce::dontSendNotification);
    speed.setSliderStyle (juce::Slider::LinearHorizontal);
    speed.setTextBoxStyle (juce::Slider::TextBoxRight, false, 84, 22);
    speed.setRange (10.0, 400.0, 1.0);
    speed.setSkewFactorFromMidPoint (100.0);
    speed.setTextValueSuffix (" %");
    speed.setValue (clip.speed * 100.0, juce::dontSendNotification);
    speed.setDoubleClickReturnValue (true, 100.0);
    speed.setColour (juce::Slider::thumbColourId, colours::accent);
    duration = getVideoDuration (clip.file);
    setUpSeconds (in, 0.0, duration, clip.in);
    setUpSeconds (out, 0.0, duration, clip.out > clip.in ? clip.out : duration);
    for (auto* s : { &speed, &in, &out })
    {
        s->onDragEnd = [this] { apply(); };
        s->onValueChange = [this, s] { if (! s->isMouseButtonDown()) apply(); };
    }
    loop.onClick = beats.onChange = [this] { apply(); };
    for (auto* x : std::initializer_list<juce::Component*> { &loop, &beats, &speed, &in, &out })
        addAndMakeVisible (x);
    speed.setEnabled (clip.beats == 0);
    in.setEnabled (duration > 0.0);
    out.setEnabled (duration > 0.0);
    setSize (400, 196);
}

void ClipEditor::apply()
{
    auto clip = video.getClip (layer, column);
    clip.loop = loop.getToggleState();
    clip.beats = beats.getSelectedId() - 1;
    clip.speed = speed.getValue() * 0.01;
    clip.in = in.getValue();
    clip.out = out.getValue() >= duration - 0.01 || out.getValue() <= in.getValue() ? 0.0 : out.getValue();
    speed.setEnabled (clip.beats == 0);
    if (! (clip == video.getClip (layer, column)))
        video.setClip (layer, column, clip);
}

void ClipEditor::resized()
{
    auto area = getLocalBounds().reduced (10).withTrimmedTop (26);
    const auto row = [&area] { auto r = area.removeFromTop (26); area.removeFromTop (6); return r.withTrimmedLeft (90); };
    auto r = row();
    loop.setBounds (r.removeFromLeft (100));
    beats.setBounds (r);
    speed.setBounds (row());
    in.setBounds (row());
    out.setBounds (row());
}

void ClipEditor::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().reduced (10);
    g.setColour (colours::text);
    g.setFont (uiFont (14.0f, true));
    g.drawText (video.getClip (layer, column).file.getFileName(), area.removeFromTop (20), juce::Justification::centredLeft, true);
    area.removeFromTop (6);
    g.setFont (uiFont (13.0f));
    for (auto* name : { "Ablauf", "Tempo", "Anfang", "Ende" })
    {
        g.drawText (name, area.removeFromTop (26).removeFromLeft (86), juce::Justification::centredLeft);
        area.removeFromTop (6);
    }
    g.setColour (colours::dimText);
    g.drawText (T8 ("Gilt ab dem nächsten Start des Clips."), area, juce::Justification::centredLeft);
}

//==============================================================================
SongVideoEditor::SongVideoEditor (AudioServices& a, std::int64_t id) : audio (a), track (id)
{
    const auto assigned = audio.library.getVideos (id);
    videos = assigned.value_or (std::vector<SongVideo>());
    mode.addItemList ({ "Automatisch suchen (gleicher Name)", "Diese Videos verwenden", "Kein Video" }, 1);
    mode.setSelectedId (! assigned.has_value() ? 1 : assigned->empty() ? 3 : 2, juce::dontSendNotification);
    mode.onChange = [this] { save(); updateMode(); };
    list.setRowHeight (24);
    add.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (T8 ("Videos zum Song wählen"), videos.empty() ? juce::File::getSpecialLocation (juce::File::userMoviesDirectory) : videos.back().file, videoPattern);
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles | juce::FileBrowserComponent::canSelectMultipleItems,
                              [this] (const juce::FileChooser& c) { addFiles (c.getResults()); });
    };
    remove.onClick = [this]
    {
        const int row = list.getSelectedRow();
        if (row < 0 || row >= (int) videos.size()) return;
        videos.erase (videos.begin() + row);
        list.updateContent();
        list.selectRow (juce::jmin (row, (int) videos.size() - 1));
        save();
        showSelected();
    };
    up.onClick = [this] { move (-1); };
    down.onClick = [this] { move (1); };
    position.setTooltip (T8 ("Übernimmt die aktuelle Position oder einen Cue-Punkt, wenn der Track auf einem Deck liegt"));
    position.onClick = [this] { chooseOffset(); };

    auto* t = audio.library.find (id);
    setUpSeconds (offset, -120.0, juce::jmax (60.0, t != nullptr ? t->duration : 600.0), 0.0);
    setUpSeconds (start, 0.0, 600.0, 0.0);
    setUpSeconds (end, 0.0, 600.0, 0.0);
    offset.setTooltip (T8 ("Stelle im Song, an der das Video beginnt. Negativ: Das Video ist beim Songanfang schon gelaufen."));
    end.setTooltip ("0 = bis zum Ende des Videos");
    for (auto* s : { &offset, &start, &end })
    {
        s->setDoubleClickReturnValue (true, 0.0);
        s->onDragEnd = [this] { save(); };
        s->onValueChange = [this, s]
        {
            const int row = list.getSelectedRow();
            if (row < 0 || row >= (int) videos.size()) return;
            auto& v = videos[(size_t) row];
            v.offset = offset.getValue(); v.start = start.getValue(); v.end = end.getValue();
            list.repaintRow (row);
            if (! s->isMouseButtonDown()) save();
        };
    }
    loop.onClick = [this] { if (const int row = list.getSelectedRow(); row >= 0 && row < (int) videos.size()) { videos[(size_t) row].loop = loop.getToggleState(); save(); } };
    for (auto* x : std::initializer_list<juce::Component*> { &mode, &list, &add, &remove, &up, &down, &position, &offset, &start, &end, &loop })
        addAndMakeVisible (x);
    list.selectRow (0);
    setSize (640, 440);
    showSelected();
    updateMode();
}

void SongVideoEditor::addFiles (const juce::Array<juce::File>& files)
{
    for (auto& f : files)
        if (isVisualFile (f)) videos.push_back ({ f });
    if (files.isEmpty()) return;
    mode.setSelectedId (2, juce::dontSendNotification);
    list.updateContent();
    list.selectRow ((int) videos.size() - 1);
    save();
    showSelected();
    updateMode();
}

void SongVideoEditor::move (int by)
{
    const int row = list.getSelectedRow(), to = row + by;
    if (row < 0 || to < 0 || to >= (int) videos.size()) return;
    std::swap (videos[(size_t) row], videos[(size_t) to]);
    list.selectRow (to);
    list.repaint();
    save();
}

void SongVideoEditor::save()
{
    const int m = mode.getSelectedId();
    // Ohne Eintrag wäre "Diese Videos" dasselbe wie "Kein Video"; bis dahin bleibt es bei der Automatik.
    if (m == 1 || (m == 2 && videos.empty())) audio.library.setVideos (track, std::nullopt);
    else                                      audio.library.setVideos (track, m == 2 ? videos : std::vector<SongVideo>());
}

void SongVideoEditor::updateMode()
{
    const bool own = mode.getSelectedId() == 2;
    for (auto* x : std::initializer_list<juce::Component*> { &list, &remove, &up, &down })
        x->setEnabled (own);
    showSelected();
}

void SongVideoEditor::showSelected()
{
    const int row = list.getSelectedRow();
    const bool ok = mode.getSelectedId() == 2 && row >= 0 && row < (int) videos.size();
    const auto v = ok ? videos[(size_t) row] : SongVideo {};
    offset.setValue (v.offset, juce::dontSendNotification);
    start.setValue (v.start, juce::dontSendNotification);
    end.setValue (v.end, juce::dontSendNotification);
    loop.setToggleState (v.loop, juce::dontSendNotification);
    for (auto* x : std::initializer_list<juce::Component*> { &offset, &start, &end, &loop, &position })
        x->setEnabled (ok);
}

void SongVideoEditor::chooseOffset()
{
    juce::PopupMenu m;
    for (int d = 0; d < AudioEngine::numDecks; ++d)
        if (const auto t = audio.loader.getTrack (d); t != nullptr && t->libraryId == track)
        {
            const auto item = [&] (const juce::String& name, double seconds)
            {
                if (seconds >= 0.0) m.addItem (name + ":  " + juce::String (seconds, 2) + " s", [safe = SafePointer<SongVideoEditor> (this), seconds] { if (safe != nullptr) safe->offset.setValue (seconds, juce::sendNotificationSync); });
            };
            item ("Aktuelle Position (Deck " + deckLetter (d) + ")", audio.engine.deck (d).getPosition().frame / t->sampleRate);
            item ("Cue", t->meta.cue.load());
            for (int i = 0; i < numHotCues; ++i)
                item ("Hot Cue " + juce::String (i + 1), t->meta.hotCues[(size_t) i].load());
            break;
        }
    if (m.getNumItems() == 0)
        m.addItem ("Track zuerst auf ein Deck laden", false, false, [] {});
    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (position));
}

void SongVideoEditor::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row >= (int) videos.size()) return;
    const auto& v = videos[(size_t) row];
    if (selected) g.fillAll (colours::accent.withAlpha (0.28f));
    const bool missing = ! v.file.existsAsFile();
    g.setColour (missing ? juce::Colour (0xffe06666) : colours::text);
    g.setFont (uiFont (14.0f));
    g.drawText ((missing ? "[fehlt] " : "") + v.file.getFileName(), 6, 0, w - 130, h, juce::Justification::centredLeft, true);
    g.setColour (colours::dimText);
    g.drawText ("ab " + juce::String (v.offset, 2) + " s", w - 120, 0, 112, h, juce::Justification::centredRight);
}

void SongVideoEditor::resized()
{
    auto area = getLocalBounds().reduced (14).withTrimmedTop (28);
    mode.setBounds (area.removeFromTop (26).withTrimmedLeft (130).withWidth (300));
    area.removeFromTop (8);
    auto bottom = area.removeFromBottom (4 * 32);
    area.removeFromBottom (8);
    auto buttons = area.removeFromRight (120);
    area.removeFromRight (8);
    list.setBounds (area);
    for (auto* b : { &add, &remove, &up, &down })
    {
        b->setBounds (buttons.removeFromTop (26));
        buttons.removeFromTop (6);
    }
    const auto row = [&bottom] { return bottom.removeFromTop (32).withTrimmedLeft (130).reduced (0, 3); };
    auto r = row();
    position.setBounds (r.removeFromRight (120));
    offset.setBounds (r.withTrimmedRight (8));
    start.setBounds (row().withTrimmedRight (128));
    end.setBounds (row().withTrimmedRight (128));
    loop.setBounds (row());
}

void SongVideoEditor::paint (juce::Graphics& g)
{
    g.fillAll (colours::panel);
    auto area = getLocalBounds().reduced (14);
    g.setColour (colours::text);
    g.setFont (uiFont (15.0f, true));
    if (auto* t = audio.library.find (track))
        g.drawText (t->stored.artist + (t->stored.artist.isEmpty() ? "" : " - ") + t->stored.title, area.removeFromTop (22), juce::Justification::centredLeft, true);
    g.setFont (uiFont (13.0f));
    g.drawText ("Videos", mode.getBounds().withX (14).withWidth (120), juce::Justification::centredLeft);
    for (auto [c, name] : { std::pair<juce::Component*, const char*> { &offset, "Einsatz im Song" }, { &start, "Anfang im Video" }, { &end, "Ende im Video" }, { &loop, "Schleife" } })
        g.drawText (name, c->getBounds().withX (14).withWidth (120), juce::Justification::centredLeft);
}

void showSongVideoEditor (AudioServices& audio, std::int64_t track, juce::Component* parent)
{
    if (audio.library.find (track) == nullptr) return;
    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new SongVideoEditor (audio, track));
    o.dialogTitle = "Videos zum Song";
    o.dialogBackgroundColour = colours::panel;
    o.componentToCentreAround = parent;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    o.launchAsync();
}
}
