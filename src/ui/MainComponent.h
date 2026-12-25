#pragma once
#include "Bars.h"
#include "DeckPanel.h"
#include "EffectsPanel.h"
#include "KeyMap.h"
#include "LayoutEngine.h"
#include "LibraryPanel.h"
#include "MixerPanel.h"
#include "ParallelWaves.h"
#include "VideoPanel.h"
#include "settings/SettingsManager.h"

namespace dj
{
/** Ziehbare Trennleiste. */
class Splitter : public juce::Component
{
public:
    explicit Splitter (bool verticalBar);
    std::function<void()> onDragStart, onDragEnd;
    std::function<void (int delta)> onDrag;
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override  { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override    { if (onDragEnd) onDragEnd(); }

private:
    const bool vertical;
    int start = 0;
};

class MainComponent : public juce::Component, private juce::ChangeListener, public juce::DragAndDropContainer
{
public:
    MainComponent (ControlRegistry&, SettingsManager&, AudioServices&);
    ~MainComponent() override;
    void showMessage (const juce::String& m) { statusBar.setMessage (m); }
    void updateDisplays();      // sofort statt beim nächsten Bildaufbau (Selbsttest)

    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    bool runKey (const juce::KeyPress&);
    void releaseKeys();
    void changeListenerCallback (juce::ChangeBroadcaster*) override { repaint(); }     // Lernrahmen
    void openSettings();
    void showBounds (juce::Component&, juce::Rectangle<int>);

    ControlRegistry& registry;
    SettingsManager& settings;
    AudioServices& audio;
    KeyMap keys { settings };
    LayoutState layout;
    std::map<int, Control*> heldKeys;           // gedrückte Tasten; Wiederholungen der Tastatur zählen nicht
    int dragStart = 0;

    TopBar topBar;
    StatusBar statusBar;
    EffectsPanel effects;
    MixerPanel mixer;
    LibraryPanel library;
    VideoPanel video;
    std::vector<std::unique_ptr<DeckPanel>> decks;
    ParallelWaves waves;
    Splitter lowerSplitter { false }, videoSplitter { true };
    juce::Component::SafePointer<juce::DialogWindow> settingsWindow;
    std::vector<ControlRegistry::Subscription> subscriptions;
    juce::TooltipWindow tooltips { this, 500 };
    // Verteilt Registry-Änderungen einmal pro Bildaufbau auf dem UI-Thread.
    juce::VBlankAttachment vblank { this, [this] { releaseKeys(); registry.dispatchChanges(); } };
};
}
