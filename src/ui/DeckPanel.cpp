#include "DeckPanel.h"
#include "GridEditor.h"
#include "Theme.h"
#include "audio/AudioDecoder.h"
#include "core/ControlCatalog.h"
#include "core/Musical.h"
#include "library/MusicLibrary.h"
#include "video/NowPlaying.h"
#include <tuple>

namespace dj
{
/** Verteilt eine Tastenreihe; lange Beschriftungen bekommen etwas mehr Platz. */
static void layoutRow (std::vector<std::unique_ptr<BoundButton>>& row, juce::Rectangle<int> area)
{
    const auto weight = [] (const BoundButton& b) { return b.getButtonText().length() >= 4 ? 4 : 3; };
    int total = 0, position = 0;
    for (auto& b : row)
        total += weight (*b);

    for (auto& b : row)
    {
        const int x0 = area.getX() + area.getWidth() * position / total;
        position += weight (*b);
        const int x1 = area.getX() + area.getWidth() * position / total;
        b->setBounds (x0, area.getY(), x1 - x0 - (position < total ? 3 : 0), area.getHeight());
    }
}

DeckPanel::DeckPanel (ControlRegistry& r, AudioServices& a, int d)
    : registry (r), audio (a), deck (d), colour (deckColour (d)),
      pitch (r, deckId (d, "pitch"), "PITCH", colour, BoundSlider::Style::vertical),
      bendDown (r, deckId (d, "bend.down"), "-", colour), bendUp (r, deckId (d, "bend.up"), "+", colour), range (r, deckId (d, "range"), "8%", colour)
{
    waveform = std::make_unique<WaveformView> (audio.engine.deck (deck), colour);
    overview = std::make_unique<OverviewView> (audio.engine.deck (deck), colour);
    addAndMakeVisible (*waveform);
    addAndMakeVisible (*overview);
    title = "Kein Track geladen";
    addAndMakeVisible (pitch);
    addAndMakeVisible (bendDown);
    addAndMakeVisible (bendUp);
    addAndMakeVisible (range);
    addAndMakeVisible (grid);
    grid.setWantsKeyboardFocus (false);
    grid.setTooltip ("Tempo und Beatgrid von Hand korrigieren");
    grid.onClick = [this] { openGridEditor(); };

    addButton (transport, "play", "PLAY");
    addButton (transport, "cue", "CUE");
    addButton (transport, "sync", "SYNC");
    addButton (transport, "keylock", "KEY");
    addButton (transport, "quantize", "QNT");
    addButton (transport, "slip", "SLIP");
    titleButton = &addButton (transport, "title", "TITEL");
    if (hasEngine())
        titleButton->setTooltip (T8 ("Diesen Track auf der Titelanzeige zeigen, bis er nicht mehr läuft.\nNochmals drücken: wieder automatisch. Farbige Schrift: wird gerade angezeigt."));

    addButton (loops, "loop.in", "IN");
    addButton (loops, "loop.out", "OUT");
    addButton (loops, "loop.half", "/2");
    loopButton = &addButton (loops, "loop.active", "4");
    addButton (loops, "loop.double", "x2");
    addButton (loops, "loop.roll", "ROLL");
    addButton (loops, "jump.back", "<<");
    addButton (loops, "jump.forward", ">>");

    for (int i = 0; i < numHotCues; ++i)
    {
        auto& b = addButton (hotCues, "hotcue." + juce::String (i + 1), juce::String (i + 1));
        b.setColour (juce::TextButton::buttonOnColourId, hotCueColour (i));
        if (! hasEngine())
            continue;
        b.setTooltip (b.getTooltip() + T8 ("\nLeer: setzen. Belegt: hinspringen. Rechtsklick: löschen"));
        b.setLit (false);
        b.onRightClick = [this, i]
        {
            if (track != nullptr && track->meta.hotCues[(size_t) i].load() >= 0.0)
            {
                track->meta.hotCues[(size_t) i] = -1.0;
                track->meta.changed();
            }
        };
    }

    const auto bind = [this] (const char* id, std::function<void (int)> show)
    {
        const auto name = deckId (deck, id);
        show (juce::roundToInt (registry.get (name).get()));
        subscriptions.push_back (registry.subscribe (name, [show] (double v) { show (juce::roundToInt (v)); }));
    };
    bind ("range", [this] (int i) { range.setButtonText (juce::String (juce::roundToInt (pitchRanges[(size_t) i] * 100.0)) + "%"); });
    bind ("loop.size", [this] (int i)
    {
        loopButton->setButtonText (loopSizeText (i));
        if (hasEngine())
            loopButton->setTooltip ("Loop mit " + loopSizeText (i) + T8 (" Beats an/aus. Diese Länge gilt auch für Roll und Beat Jump."));
    });
}

BoundButton& DeckPanel::addButton (std::vector<std::unique_ptr<BoundButton>>& row, const juce::String& id, const juce::String& text)
{
    auto& b = *row.emplace_back (std::make_unique<BoundButton> (registry, deckId (deck, id), text, colour));
    addAndMakeVisible (b);
    return b;
}

void DeckPanel::resized()
{
    auto area = getLocalBounds().reduced (6);
    const bool compact = area.getHeight() < 230;
    header = area.removeFromTop (compact ? 34 : 48);
    area.removeFromTop (3);

    auto side = area.removeFromRight (40);
    area.removeFromRight (5);
    range.setBounds (side.removeFromTop (18));
    side.removeFromTop (2);
    grid.setBounds (side.removeFromTop (18));
    side.removeFromTop (2);
    auto bend = side.removeFromBottom (22);
    bendDown.setBounds (bend.removeFromLeft (19));
    bendUp.setBounds (bend.removeFromRight (19));
    side.removeFromBottom (3);
    pitch.setBounds (side);

    const int rowHeight = compact ? 22 : juce::jlimit (24, 34, area.getHeight() / 8);
    for (auto* row : { &hotCues, &loops, &transport })
    {
        layoutRow (*row, area.removeFromBottom (rowHeight));
        area.removeFromBottom (3);
    }

    const auto top = area.removeFromTop (compact ? 10 : 28);
    area.removeFromTop (3);
    if (hasEngine())
    {
        overview->setBounds (top);
        waveform->setBounds (area);
    }
}

void DeckPanel::paint (juce::Graphics& g)
{
    drawPanel (g, getLocalBounds());

    auto h = header;
    auto badge = h.removeFromLeft (h.getHeight()).reduced (2);
    g.setColour (colour);
    g.fillRoundedRectangle (badge.toFloat(), 4.0f);
    g.setColour (colours::background);
    g.setFont (uiFont ((float) badge.getHeight() * 0.7f, true));
    g.drawText (deckLetter (deck), badge, juce::Justification::centred);
    h.removeFromLeft (8);

    // Rechts: Messwerte. Ohne Track bewusst Platzhalter statt erfundener Zahlen.
    const auto field = [&] (const juce::String& name, const juce::String& value, int width)
    {
        auto f = h.removeFromRight (width);
        g.setColour (colours::dimText);
        g.setFont (uiFont (10.0f));
        g.drawText (name, f.removeFromTop (12), juce::Justification::centredRight);
        g.setColour (colours::text);
        g.setFont (uiFont (juce::jmin (20.0f, (float) f.getHeight()), true));
        g.drawText (value, f, juce::Justification::centredRight);
    };
    bpmArea = h.withLeft (h.getRight() - 66);
    field (isMaster ? "MASTER" : "BPM", bpmText, 66);
    if (h.getWidth() > 200) field ("PITCH", pitchText, 60);
    field ("REST", remaining, 54);
    if (h.getWidth() > 260) field ("ZEIT", elapsed, 54);
    if (h.getWidth() > 240) field ("TONART", key, 68);

    if (cover.isValid() && h.getWidth() > 150)
    {
        g.drawImage (cover, h.removeFromLeft (h.getHeight()).reduced (2).toFloat(), juce::RectanglePlacement::centred);
        h.removeFromLeft (6);
    }
    g.setColour (colours::text);
    if (header.getHeight() > 40 && artist.isNotEmpty())
    {
        g.setFont (uiFont (17.0f, true));
        g.drawText (title, h.removeFromTop (h.getHeight() * 11 / 20), juce::Justification::bottomLeft, true);
        g.setColour (colours::dimText);
        g.setFont (uiFont (14.0f));
        g.drawText (artist, h, juce::Justification::topLeft, true);
    }
    else
    {
        g.setFont (uiFont (header.getHeight() > 40 ? 18.0f : 14.0f, true));
        g.drawText (artist.isNotEmpty() ? artist + " - " + title : title, h, juce::Justification::centredLeft, true);
    }

    if (dropHighlight)
    {
        g.setColour (colour);
        g.drawRoundedRectangle (getLocalBounds().toFloat().reduced (1.0f), 4.0f, 2.0f);
    }
}

void DeckPanel::update()
{
    if (! hasEngine())
        return;

    if (auto current = audio.loader.getTrack (deck); current != track)
    {
        track = std::move (current);
        waveform->setTrack (track);
        overview->setTrack (track);
        cover = {};
        if (track != nullptr)
            audio.library.loadCover (track->file, [safe = SafePointer<DeckPanel> (this), t = track] (juce::Image image)
            {
                if (safe != nullptr && safe->track == t)
                {
                    safe->cover = image;
                    safe->repaint (safe->header);
                }
            });
        repaint (header);
    }

    auto newTitle = track != nullptr ? track->title : juce::String ("Kein Track geladen");
    if (audio.loader.isLoading (deck) && (track == nullptr || track->isComplete()))
        newTitle = T8 ("Lädt …");
    juce::String newElapsed ("--:--"), newRemaining ("--:--");
    juce::String newArtist, newBpm ("---.--"), newKey ("--"), newPitch;
    const auto p = audio.engine.deck (deck).getPosition();
    const double percent = (p.tempo - 1.0) * 100.0;
    newPitch = (percent < 0.0 ? "" : "+") + juce::String (percent, std::abs (percent) < 9.95 ? 2 : 1) + "%";

    if (track != nullptr)
    {
        // Position zwischen zwei Audioblöcken hochrechnen, damit die Wellenform gleichmäßig läuft.
        const double age = juce::jlimit (0.0, 100.0, juce::Time::getMillisecondCounterHiRes() - p.timeMs);
        const double frame = juce::jmin ((double) track->totalFrames(), p.frame + age * 0.001 * p.framesPerSecond);
        const DeckView view { frame, p.cueFrame, p.loopStart, p.loopEnd, p.loopActive >= 0.5, track->meta.revision.load() };
        waveform->update (view);
        overview->update (view);
        newArtist = track->artist;
        if (const double bpm = track->meta.bpm.load(); bpm > 0.0)
            newBpm = juce::String (bpm * p.tempo, 2);
        newKey = keyText (track->meta.key.load());

        const auto format = [] (double seconds)
        {
            const int s = juce::jmax (0, (int) seconds);
            return juce::String (s / 60).paddedLeft ('0', 2) + ":" + juce::String (s % 60).paddedLeft ('0', 2);
        };
        newElapsed = format (frame / track->sampleRate);
        newRemaining = "-" + format (track->lengthSeconds() - frame / track->sampleRate);
    }

    const bool shown = audio.nowPlaying.getShownDeck() == deck && registry.get ("nowplaying.on").isOn();
    titleButton->setColour (juce::TextButton::textColourOffId, shown ? colour : colours::text);
    updateHotCues();
    const bool newMaster = audio.engine.getMasterDeck() == deck;
    if (std::tie (newTitle, newElapsed, newRemaining, newArtist, newBpm, newKey, newPitch, newMaster)
        != std::tie (title, elapsed, remaining, artist, bpmText, key, pitchText, isMaster))
    {
        artist = newArtist;
        bpmText = newBpm;
        key = newKey;
        pitchText = newPitch;
        isMaster = newMaster;
        title = newTitle;
        elapsed = newElapsed;
        remaining = newRemaining;
        repaint (header);
    }
}

void DeckPanel::updateHotCues()
{
    for (size_t i = 0; i < hotCues.size(); ++i)
        if (const bool lit = track != nullptr && track->meta.hotCues[i].load() >= 0.0; lit != hotCues[i]->getToggleState())
            hotCues[i]->setLit (lit);
}

void DeckPanel::openGridEditor()
{
    juce::CallOutBox::launchAsynchronously (std::make_unique<GridEditor> (audio, deck), grid.getScreenBounds(), nullptr);
}

bool DeckPanel::isInterestedInDragSource (const SourceDetails& d) { return hasEngine() && d.description.toString().startsWith ("tracks:"); }

void DeckPanel::itemDropped (const SourceDetails& d)
{
    setDropHighlight (false);
    const auto id = d.description.toString().fromFirstOccurrenceOf (":", false, false).getLargeIntValue();
    if (auto* t = audio.library.find (id))
        audio.loader.load (deck, t->file());
}

void DeckPanel::setDropHighlight (bool on)
{
    dropHighlight = on;
    repaint();
}

void DeckPanel::filesDropped (const juce::StringArray& files, int, int)
{
    setDropHighlight (false);
    if (! files.isEmpty())
        audio.loader.load (deck, juce::File (files[0]));
}

void DeckPanel::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (hasEngine() && header.contains (e.getPosition()) ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void DeckPanel::mouseUp (const juce::MouseEvent& e)
{
    if (hasEngine() && e.mouseWasClicked() && header.contains (e.getPosition()))
        bpmArea.contains (e.getPosition()) ? openGridEditor() : chooseFile();
}

void DeckPanel::chooseFile()
{
    static juce::File lastFolder = juce::File::getSpecialLocation (juce::File::userMusicDirectory);
    chooser = std::make_unique<juce::FileChooser> ("Track auf Deck " + deckLetter (deck) + " laden", lastFolder, AudioDecoder::fileChooserPattern());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c)
    {
        if (const auto file = c.getResult(); file != juce::File())
        {
            lastFolder = file.getParentDirectory();
            audio.loader.load (deck, file);
        }
    });
}
}
