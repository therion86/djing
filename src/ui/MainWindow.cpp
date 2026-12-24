#include "MainWindow.h"
#include "LayoutEngine.h"
#include "MainComponent.h"
#include "Theme.h"

namespace dj
{
MainWindow::MainWindow (ControlRegistry& r, SettingsManager& s, AudioServices& a)
    : DocumentWindow ("Djing", colours::background, allButtons), settings (s)
{
    juce::Desktop::getInstance().setGlobalScaleFactor ((float) r.get ("ui.scale").get());
    setUsingNativeTitleBar (true);
    setResizable (true, false);
    setContentOwned (new MainComponent (r, s, a), true);

    // Die Mindestgröße gilt für den Inhalt; der native Rahmen kommt hinzu.
    juce::BorderSize<int> frame;
    if (auto* peer = getPeer())
        if (const auto size = peer->getFrameSizeIfPresent())
            frame = *size;
    setResizeLimits (minWindowWidth + frame.getLeftAndRight(), minWindowHeight + frame.getTopAndBottom(), 16000, 16000);

    const auto state = settings.get ("window.state", "").toString();
    if (state.isEmpty() || ! restoreWindowStateFromString (state))
    {
        const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        const auto area = display != nullptr ? display->userBounds.toNearestInt() : juce::Rectangle<int> (1280, 720);
        centreWithSize (juce::jmin (1600, area.getWidth() - 40), juce::jmin (900, area.getHeight() - 60));
    }

    subscriptions.push_back (r.subscribe ("ui.fullscreen", [this] (double v) { setKiosk (v >= 0.5); }));
    subscriptions.push_back (r.subscribe ("ui.scale", [] (double v) { juce::Desktop::getInstance().setGlobalScaleFactor ((float) v); }));

    setVisible (true);
    getContentComponent()->grabKeyboardFocus();
    ready = true;
    if (r.get ("ui.fullscreen").isOn())
        setKiosk (true);
}

MainWindow::~MainWindow()
{
    ready = false;
    if (kiosk)
        juce::Desktop::getInstance().setKioskModeComponent (nullptr);
}

void MainWindow::setKiosk (bool on)
{
    if (kiosk == on)
        return;
    // Reihenfolge: Während des Umschaltens darf die normale Fensterposition nicht überschrieben werden.
    kiosk = true;
    juce::Desktop::getInstance().setKioskModeComponent (on ? this : nullptr, false);
    kiosk = on;
    if (auto* content = getContentComponent())
        content->grabKeyboardFocus();
}

void MainWindow::rememberBounds()
{
    if (ready && ! kiosk && isVisible() && ! isMinimised())
        settings.set ("window.state", getWindowStateAsString());
}

void MainWindow::showMessage (const juce::String& m)
{
    if (auto* main = dynamic_cast<MainComponent*> (getContentComponent()))
        main->showMessage (m);
}

void MainWindow::moved()   { DocumentWindow::moved();   rememberBounds(); }
void MainWindow::resized() { DocumentWindow::resized(); rememberBounds(); }
void MainWindow::closeButtonPressed() { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }
}
