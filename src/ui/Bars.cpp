#include "Bars.h"
#include "Theme.h"
#include "light/LightManager.h"
#include "video/VideoManager.h"

namespace dj
{
TopBar::TopBar (ControlRegistry& r)
{
    for (auto [id, text] : { std::pair { "ui.fourdecks", "4 Decks" }, { "ui.show.mixer", "Mixer" }, { "ui.show.effects", "Effekte" }, { "ui.show.waves", "Parallel" },
                             { "ui.show.library", "Bibliothek" }, { "ui.show.video", "Video" }, { "ui.show.light", "Licht" }, { "nowplaying.on", "Titelanzeige" }, { "controller.learn", "MIDI Learn" }, { "ui.fullscreen", "Vollbild" } })
        addAndMakeVisible (*buttons.emplace_back (std::make_unique<BoundButton> (r, id, text, colours::accent)));

    settings.setWantsKeyboardFocus (false);
    settings.onClick = [this] { if (onOpenSettings) onOpenSettings(); };
    addAndMakeVisible (settings);
    startTimer (1000);
}

void TopBar::resized()
{
    auto area = getLocalBounds().reduced (8, 7);
    area.removeFromLeft (84);
    area.removeFromRight (62);
    settings.setBounds (area.removeFromRight (98));
    const int width = juce::jmin (85, area.getWidth() / (int) buttons.size() - 3);
    for (auto& b : buttons)
    {
        b->setBounds (area.removeFromLeft (width));
        area.removeFromLeft (3);
    }
}

void TopBar::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().reduced (12, 0);
    g.setColour (colours::text);
    g.setFont (uiFont (21.0f, true));
    g.drawText ("DJING", area.removeFromLeft (76), juce::Justification::centredLeft);
    g.setFont (uiFont (16.0f, true));
    g.drawText (juce::Time::getCurrentTime().toString (false, true, false, true), area.removeFromRight (56), juce::Justification::centredRight);
}

StatusBar::StatusBar (AudioServices& a) : audio (a) { startTimer (1000); }

void StatusBar::setMessage (const juce::String& m)
{
    message = m;
    messageSeconds = 10;
    repaint();
}

void StatusBar::timerCallback()
{
    sample = monitor.update();
    hasSample = true;
    if (messageSeconds > 0 && --messageSeconds == 0)
        message.clear();
    repaint();
}

void StatusBar::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().reduced (12, 0);
    g.setFont (uiFont (12.0f));
    g.setColour (colours::dimText);
    const auto dash = T8 ("–");
    const auto stats = audio.engine.getStats();
    const bool running = audio.devices.isRunning();
    const auto video = audio.video.getEngine().getStatus();
    const auto light = audio.light.getStatus();
    const auto right = "Audio-Last " + (running ? juce::String (juce::roundToInt (stats.load * 100.0f)) + " %" : dash) + "    Aussetzer " + (running ? juce::String (stats.dropouts) : dash)
                     + "    CPU " + (hasSample ? juce::String (sample.cpu * 100.0, 1) + " %" : dash)
                     + "    RAM " + (hasSample ? juce::String (juce::roundToInt (sample.memoryMB)) + " MB" : dash)
                     + "    GPU " + (gpu.get() >= 0.0 ? juce::String (juce::roundToInt (gpu.get() * 100.0)) + " %" : dash)
                     + "    Video " + (video.fps > 0.0 ? juce::String (juce::roundToInt (video.fps)) + (video.output ? " fps" : " fps (Vorschau)") : "aus")
                     + "    Licht " + (light.error.isNotEmpty() ? "Fehler" : light.sending ? "an" : "aus");
    g.drawText (right, area.removeFromRight (580), juce::Justification::centredRight);
    area.removeFromRight (16);

    // Links: Hinweise haben Vorrang vor dem Gerätestatus.
    g.setColour (message.isEmpty() && running ? colours::dimText : colours::warning);
    g.drawText (message.isEmpty() ? "Audio: " + audio.devices.getStatusText() : message, area, juce::Justification::centredLeft, true);
}
}
