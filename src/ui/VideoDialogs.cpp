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
SongVideoEditor::SongVideoEditor (AudioServices& a, std::int64_t id) : audio (a), track (id), fit (a, id)
{
    const auto assigned = audio.library.getVideos (id);
    videos = assigned.value_or (std::vector<SongVideo>());
    // Ohne eigene Zuordnung das zeigen, was gerade auf dem Deck läuft
    for (int d = 0; d < numDecks && ! assigned.has_value(); ++d)
        if (const auto t = audio.loader.getTrack (d); t != nullptr && t->libraryId == id && audio.video.getDeckState (d).origin == VideoManager::Origin::automatic && videos.empty())
            for (auto& v : audio.video.getDeckState (d).videos) videos.push_back ({ v.file });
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
    speed.setSliderStyle (juce::Slider::LinearHorizontal);
    speed.setTextBoxStyle (juce::Slider::TextBoxRight, false, 84, 22);
    speed.setRange (90.0, 110.0, 0.01);
    speed.setTextValueSuffix (" %");
    speed.setColour (juce::Slider::thumbColourId, colours::accent);
    speed.setTooltip (T8 ("Über 100 % läuft das Video schneller als in der Datei. Der Song bleibt, wie er ist."));
    fit.onChange = [this] (const SongVideo& v, bool finished) { changeSelected (v, finished); };
    fit.onAutomatic = [this]
    {
        const int row = list.getSelectedRow();
        auto* t = audio.library.find (track);
        if (row < 0 || row >= (int) videos.size() || t == nullptr) return;
        videos[(size_t) row] = SongVideo { videos[(size_t) row].file, 0.0, 0.0, 0.0, videos[(size_t) row].loop };
        audio.video.fitAgain (track, t->file(), videos[(size_t) row].file);
        if (mode.getSelectedId() == 2) save();
        showSelected();
    };
    audio.video.addChangeListener (this);
    offset.setTooltip (T8 ("Stelle im Song, an der das Video beginnt. Negativ: Das Video ist beim Songanfang schon gelaufen."));
    end.setTooltip ("0 = bis zum Ende des Videos");
    for (auto* s : { &offset, &speed, &start, &end })
    {
        s->setDoubleClickReturnValue (true, s == &speed ? 100.0 : 0.0);
        s->onDragEnd = [this] { save(); };
        s->onValueChange = [this, s]
        {
            const int row = list.getSelectedRow();
            if (row < 0 || row >= (int) videos.size()) return;
            auto v = resolved (videos[(size_t) row]);
            // Nur den bewegten Wert übernehmen; die anderen Regler zeigen gerundete Zahlen.
            if (s == &offset)
            {
                for (auto& c : v.cuts) c.video -= (offset.getValue() - v.offset) * v.speed;     // alles gemeinsam verschieben
                v.offset = offset.getValue();
            }
            else if (s == &speed) v.speed = speed.getValue() * 0.01;
            else if (s == &start) v.start = start.getValue();
            else                  v.end = end.getValue();
            v.fit = SongVideo::Fit::manual;
            changeSelected (v, ! s->isMouseButtonDown());
        };
    }
    loop.onClick = [this] { if (const int row = list.getSelectedRow(); row >= 0 && row < (int) videos.size()) { videos[(size_t) row].loop = loop.getToggleState(); save(); } };
    for (auto* x : std::initializer_list<juce::Component*> { &mode, &list, &add, &remove, &up, &down, &position, &offset, &speed, &start, &end, &loop, &fit })
        addAndMakeVisible (x);
    list.selectRow (0);
    setSize (940, 760);
    showSelected();
    updateMode();
}

SongVideoEditor::~SongVideoEditor() { audio.video.removeChangeListener (this); }

SongVideo SongVideoEditor::resolved (const SongVideo& v)
{
    auto* t = audio.library.find (track);
    return t != nullptr ? audio.video.fitted (track, t->file(), v) : v;
}

void SongVideoEditor::changeSelected (const SongVideo& v, bool finished)
{
    const int row = list.getSelectedRow();
    if (row < 0 || row >= (int) videos.size()) return;
    videos[(size_t) row] = v;
    if (mode.getSelectedId() == 1)          // wer von Hand einstellt, will genau dieses Video behalten
    {
        mode.setSelectedId (2, juce::dontSendNotification);
        updateMode();
    }
    else showSelected();
    list.repaintRow (row);
    if (finished) save();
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
    list.setEnabled (mode.getSelectedId() != 3);
    for (auto* x : std::initializer_list<juce::Component*> { &remove, &up, &down })
        x->setEnabled (own);
    showSelected();
}

void SongVideoEditor::showSelected()
{
    const int row = list.getSelectedRow();
    const bool ok = mode.getSelectedId() != 3 && row >= 0 && row < (int) videos.size();
    const auto v = ok ? resolved (videos[(size_t) row]) : SongVideo {};
    for (auto [s, value] : { std::pair { &offset, v.offset }, { &speed, v.speed * 100.0 }, { &start, v.start }, { &end, v.end } })
        if (! s->isMouseButtonDown()) s->setValue (value, juce::dontSendNotification);
    fit.setVideo (v, juce::jmax (0, row));
    loop.setToggleState (v.loop, juce::dontSendNotification);
    for (auto* x : std::initializer_list<juce::Component*> { &offset, &speed, &start, &end, &loop, &position })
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
    g.drawText ("ab " + juce::String (resolved (v).offset, 2) + " s", w - 120, 0, 112, h, juce::Justification::centredRight);
}

void SongVideoEditor::resized()
{
    auto area = getLocalBounds().reduced (14).withTrimmedTop (28);
    mode.setBounds (area.removeFromTop (26).withTrimmedLeft (130).withWidth (300));
    area.removeFromTop (8);
    auto top = area.removeFromTop (4 * 27);
    auto buttons = top.removeFromRight (120);
    top.removeFromRight (8);
    list.setBounds (top);
    for (auto* b : { &add, &remove, &up, &down })
        b->setBounds (buttons.removeFromTop (27).withTrimmedBottom (3));
    area.removeFromTop (10);
    auto bottom = area.removeFromBottom (3 * 32);
    area.removeFromBottom (8);
    fit.setBounds (area);

    auto right = bottom.removeFromRight (bottom.getWidth() / 2).withTrimmedLeft (16);
    const auto row = [] (juce::Rectangle<int>& side) { return side.removeFromTop (32).withTrimmedLeft (110).reduced (0, 3); };
    auto r = row (bottom);
    position.setBounds (r.removeFromRight (110));
    offset.setBounds (r.withTrimmedRight (6));
    speed.setBounds (row (bottom));
    start.setBounds (row (right));
    end.setBounds (row (right));
    loop.setBounds (row (right));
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
    for (auto [c, name] : { std::pair<juce::Component*, const char*> { &offset, "Einsatz im Song" }, { &speed, "Tempo" }, { &start, "Anfang im Video" }, { &end, "Ende im Video" }, { &loop, "Schleife" } })
        g.drawText (name, c->getBounds().withX (c->getX() - 110).withWidth (106), juce::Justification::centredLeft);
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
    if (auto* window = o.launchAsync()) window->setResizeLimits (820, 660, 4000, 3000);
}
}
