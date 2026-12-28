#include "MainComponent.h"
#include "LightWindow.h"
#include "SettingsView.h"
#include "Theme.h"
#include "controllers/ControllerManager.h"
#include "core/ControlCatalog.h"

namespace dj
{
Splitter::Splitter (bool v) : vertical (v)
{
    setMouseCursor (v ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::UpDownResizeCursor);
}

void Splitter::paint (juce::Graphics& g)
{
    g.setColour (isMouseOverOrDragging() ? colours::accent : colours::outline);
    g.fillRoundedRectangle (getLocalBounds().withSizeKeepingCentre (vertical ? 2 : 60, vertical ? 60 : 2).toFloat(), 1.0f);
}

// Bildschirmkoordinaten, weil sich die Leiste beim Ziehen selbst bewegt.
void Splitter::mouseDown (const juce::MouseEvent& e)
{
    start = vertical ? e.getScreenX() : e.getScreenY();
    if (onDragStart) onDragStart();
}

void Splitter::mouseDrag (const juce::MouseEvent& e)
{
    if (onDrag) onDrag ((vertical ? e.getScreenX() : e.getScreenY()) - start);
}

MainComponent::MainComponent (ControlRegistry& r, SettingsManager& s, AudioServices& a)
    : registry (r), settings (s), audio (a), topBar (r), statusBar (a), effects (r), mixer (r, a.engine.getMixer()), library (r, a, s), video (r, a), waves (a)
{
    for (int d = 0; d < numDecks; ++d)
        decks.push_back (std::make_unique<DeckPanel> (r, a, d));

    for (auto* c : std::initializer_list<juce::Component*> { &topBar, &statusBar, &effects, &mixer, &library, &video, &lowerSplitter, &videoSplitter })
        addChildComponent (c);
    for (auto& d : decks)
        addChildComponent (*d);
    addChildComponent (waves);

    layout.lowerHeight = juce::jlimit (minLowerHeight, 4000, (int) settings.get ("layout.lowerHeight", 300));
    layout.videoShare = juce::jlimit (0.3, 0.7, (double) settings.get ("layout.videoShare", 0.5));

    const auto bind = [this] (const char* id, bool& flag)
    {
        flag = registry.get (id).isOn();
        subscriptions.push_back (registry.subscribe (id, [this, &flag] (double v)
        {
            flag = v >= 0.5;
            mixer.setFourDecks (layout.fourDecks);
            waves.setFourDecks (layout.fourDecks);
            effects.setFourDecks (layout.fourDecks);
            resized();
        }));
    };
    bind ("ui.fourdecks", layout.fourDecks);
    subscriptions.push_back (registry.subscribe ("ui.fourdecks", [this] (double v)
    {
        for (int d = 2; d < numDecks && v < 0.5; ++d)
            if (registry.get (deckId (d, "play")).isOn())
                showMessage ("Deck " + deckLetter (d) + T8 (" läuft ausgeblendet weiter. Strg+1 zeigt es wieder."));
    }));
    bind ("ui.show.mixer", layout.mixer);
    bind ("ui.show.effects", layout.effects);
    bind ("ui.show.waves", layout.waves);
    bind ("ui.show.library", layout.library);
    bind ("ui.show.video", layout.video);
    const auto colourWaves = [this] (double v) { setWaveColours ((WaveColours) juce::roundToInt (v)); repaint(); };
    colourWaves (registry.get ("ui.wave.colours").get());
    subscriptions.push_back (registry.subscribe ("ui.wave.colours", colourWaves));
    waves.setFourDecks (layout.fourDecks);
    mixer.setFourDecks (layout.fourDecks);
    effects.setFourDecks (layout.fourDecks);

    // Ausgangspunkt ist die tatsächlich angezeigte Größe, nicht der evtl. begrenzte Wunschwert.
    library.onKey = [this] (const juce::KeyPress& k) { return runKey (k); };
    lowerSplitter.onDragStart = [this] { dragStart = juce::jmax (library.getHeight(), video.getHeight()); };
    lowerSplitter.onDrag = [this] (int delta)
    {
        layout.lowerHeight = juce::jmax (minLowerHeight, dragStart - delta);
        resized();
    };
    videoSplitter.onDragStart = [this] { dragStart = video.getWidth(); };
    videoSplitter.onDrag = [this] (int delta)
    {
        layout.videoShare = juce::jlimit (0.3, 0.7, (dragStart - delta) / (double) juce::jmax (1, library.getWidth() + video.getWidth()));
        resized();
    };
    lowerSplitter.onDragEnd = videoSplitter.onDragEnd = [this]
    {
        settings.set ("layout.lowerHeight", layout.lowerHeight);
        settings.set ("layout.videoShare", layout.videoShare);
    };

    const auto showLight = [this] (double v) { if (v >= 0.5) showLightWindow (registry, audio.light, settings, this); else closeLightWindow(); };
    subscriptions.push_back (registry.subscribe ("ui.show.light", showLight));
    if (registry.get ("ui.show.light").isOn())      // war beim letzten Mal offen; erst zeigen, wenn das Hauptfenster steht
        juce::MessageManager::callAsync ([safe = SafePointer<MainComponent> (this), this, showLight] { if (safe != nullptr) showLight (registry.get ("ui.show.light").get()); });

    audio.controllers.addChangeListener (this);
    topBar.onOpenSettings = [this] { openSettings(); };
    statusBar.setMessage (settings.getLoadWarning());
    setWantsKeyboardFocus (true);
    setSize (1600, 900);
}

MainComponent::~MainComponent()
{
    audio.controllers.removeChangeListener (this);
    settingsWindow.deleteAndZero();
    closeLightWindow();
}

void MainComponent::showBounds (juce::Component& c, juce::Rectangle<int> r)
{
    c.setVisible (! r.isEmpty());
    if (! r.isEmpty())
        c.setBounds (r);
}

void MainComponent::resized()
{
    const auto l = computeLayout (getLocalBounds(), layout);
    showBounds (topBar, l.topBar);
    showBounds (statusBar, l.statusBar);
    showBounds (effects, l.effects);
    showBounds (waves, l.waves);
    showBounds (mixer, l.mixer);
    showBounds (library, l.library);
    showBounds (video, l.video);
    showBounds (lowerSplitter, l.lowerSplitter);
    showBounds (videoSplitter, l.videoSplitter);
    for (size_t d = 0; d < decks.size(); ++d)
    {
        decks[d]->setParallel (! l.waves.isEmpty());
        showBounds (*decks[d], l.decks[d]);
    }
}

void MainComponent::updateDisplays()
{
    for (auto& d : decks)
        d->update();
    waves.update();
    mixer.updateMeters();
    video.update();
}

void MainComponent::paint (juce::Graphics& g) { g.fillAll (colours::background); }

/** Führt die belegte Funktion aus (Einstellungen, Seite Tastatur). Textfelder bekommen ihre Tasten vorher. */
bool MainComponent::runKey (const juce::KeyPress& key)
{
    const auto id = keys.find (key);
    const bool loads = id.endsWith (".load");
    if (id.isEmpty() || (loads && ! library.isVisible())) return false;
    auto& c = registry.get (id);
    if (! heldKeys.emplace (key.getKeyCode(), &c).second) return true;
    if (loads)                                     library.loadSelected (id.substring (5).getIntValue() - 1);
    else if (c.spec.kind == ControlKind::toggle)   c.toggle();
    else                                           c.set (1.0);      // wirkt, solange die Taste unten ist
    return true;
}

void MainComponent::releaseKeys()
{
    std::erase_if (heldKeys, [] (auto& held)
    {
        if (juce::KeyPress::isKeyCurrentlyDown (held.first)) return false;
        if (held.second->spec.kind == ControlKind::trigger) held.second->set (0.0);
        return true;
    });
}

bool MainComponent::keyPressed (const juce::KeyPress& key)
{
    if (runKey (key)) return true;
    if (key == juce::KeyPress::escapeKey && registry.get ("controller.learn").isOn())
    {
        registry.get ("controller.learn").set (0.0);
        return true;
    }
    if (key == juce::KeyPress::escapeKey && registry.get ("ui.fullscreen").isOn())
    {
        registry.get ("ui.fullscreen").set (0.0);
        return true;
    }

    if (key == juce::KeyPress ('f', juce::ModifierKeys::ctrlModifier, 0) && library.isVisible())
    {
        library.focusSearch();
        return true;
    }
    return false;
}

void MainComponent::openSettings()
{
    if (settingsWindow != nullptr)
    {
        settingsWindow->toFront (true);
        return;
    }

    juce::DialogWindow::LaunchOptions o;
    o.content.setOwned (new SettingsView (registry, audio, settings));
    o.dialogTitle = "Djing - Einstellungen";
    o.dialogBackgroundColour = colours::panel;
    o.componentToCentreAround = this;
    o.escapeKeyTriggersCloseButton = true;
    o.useNativeTitleBar = true;
    o.resizable = true;
    settingsWindow = o.launchAsync();
}
}
