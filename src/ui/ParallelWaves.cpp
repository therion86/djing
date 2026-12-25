#include "ParallelWaves.h"
#include "Theme.h"
#include "core/ControlCatalog.h"
#include <tuple>

namespace dj
{
ParallelWaves::ParallelWaves (AudioServices& a) : audio (a)
{
    setName ("Wellenformen");
    for (int d = 0; d < AudioEngine::numDecks; ++d)
    {
        auto& r = rows[(size_t) d];
        r.shown = d < 2;
        r.wave = std::make_unique<WaveformView> (audio.engine.deck (d), deckColour (d));
        r.wave->setZoom (zoom);
        r.wave->onZoom = [this] (int z)             // sonst wären die Beats nicht mehr vergleichbar
        {
            zoom = z;
            for (auto& other : rows) other.wave->setZoom (z);
        };
        addChildComponent (*r.wave);
    }
}

void ParallelWaves::setFourDecks (bool on)
{
    fourDecks = on;
    update();
}

void ParallelWaves::update()
{
    if (! isVisible()) return;
    bool moved = false, labels = false;
    for (int d = 0; d < AudioEngine::numDecks; ++d)
    {
        auto& r = rows[(size_t) d];
        if (auto current = audio.loader.getTrack (d); current != r.track)
        {
            r.track = std::move (current);
            r.wave->setTrack (r.track);
        }
        const bool shown = d < 2 || (fourDecks && r.track != nullptr);
        moved = moved || shown != r.shown;
        r.shown = shown;
        if (! shown) continue;
        const auto p = audio.engine.deck (d).getPosition();
        juce::String bpm;
        if (r.track != nullptr)
        {
            r.wave->setStretch (1.0 / juce::jlimit (0.25, 4.0, p.tempo));
            r.wave->update (currentView (p, *r.track));
            if (const double b = r.track->meta.bpm.load(); b > 0.0) bpm = juce::String (b * p.tempo, 1);
        }
        const bool playing = std::abs (p.framesPerSecond) > 1.0, master = audio.engine.getMasterDeck() == d;
        if (std::tie (bpm, playing, master) != std::tie (r.bpm, r.playing, r.master))
        {
            r.bpm = bpm;
            r.playing = playing;
            r.master = master;
            labels = true;
        }
    }
    if (moved) resized();
    if (moved || labels) repaint();
}

void ParallelWaves::resized()
{
    const int count = (int) std::count_if (rows.begin(), rows.end(), [] (auto& r) { return r.shown; });
    auto area = getLocalBounds();
    int left = count;
    for (auto& r : rows)
    {
        r.wave->setVisible (r.shown);
        if (! r.shown) continue;
        r.wave->setBounds (area.removeFromTop ((area.getHeight() - (left - 1)) / left).withTrimmedLeft (labelWidth));
        area.removeFromTop (1);
        --left;
    }
}

void ParallelWaves::paint (juce::Graphics& g)
{
    g.fillAll (colours::outline);
    for (int d = 0; d < AudioEngine::numDecks; ++d)
    {
        const auto& r = rows[(size_t) d];
        if (! r.shown) continue;
        const auto area = r.wave->getBounds().withLeft (0).withWidth (labelWidth);
        g.setColour (colours::panel);
        g.fillRect (area);
        g.setColour (deckColour (d).withAlpha (r.playing ? 1.0f : 0.45f));
        g.fillRect (area.withWidth (18));
        g.setColour (colours::background);
        g.setFont (uiFont (14.0f, true));
        g.drawText (deckLetter (d), area.withWidth (18), juce::Justification::centred);
        g.setColour (r.master ? colours::accent : r.playing ? colours::text : colours::dimText);
        g.setFont (uiFont (13.0f, true));
        g.drawText (r.bpm.isEmpty() ? juce::String ("--") : r.bpm, area.withTrimmedLeft (20).withTrimmedRight (4), juce::Justification::centredRight);
    }
}

void ParallelWaves::paintOverChildren (juce::Graphics& g)
{
    // Stehende Decks treten zurück, bleiben zum Vorbereiten aber lesbar.
    g.setColour (juce::Colours::black.withAlpha (0.4f));
    for (auto& r : rows) if (r.shown && ! r.playing && r.track != nullptr) g.fillRect (r.wave->getBounds());
}
}
