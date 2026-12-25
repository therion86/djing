#include "SettingsView.h"
#include "AudioSettingsPage.h"
#include "ControllerPage.h"
#include "LibraryPage.h"
#include "NowPlayingPage.h"
#include "VideoPage.h"
#include "Theme.h"
#include <map>

namespace dj
{
namespace
{
struct InterfacePage : juce::Component
{
    InterfacePage (ControlRegistry& registry, const juce::File& f)
        : file (f), waves (registry, "ui.wave.colours", { "Deckfarbe", T8 ("Lautstärke (grün, gelb, rot)"), T8 ("Frequenzen (Bass, Mitten, Höhen)") })
    {
        addAndMakeVisible (waves);
        auto& control = registry.get ("ui.scale");
        for (int percent = 80; percent <= 150; percent += 10)
            scale.addItem (juce::String (percent) + " %", percent);
        const auto show = [this] (double v) { scale.setSelectedId (juce::roundToInt (v * 10.0) * 10, juce::dontSendNotification); };
        show (control.get());
        scale.onChange = [this, &control] { control.set (scale.getSelectedId() / 100.0); };
        subscription = registry.subscribe ("ui.scale", show);
        addAndMakeVisible (scale);

        openFolder.onClick = [this] { file.getParentDirectory().createDirectory(); file.getParentDirectory().startAsProcess(); };
        addAndMakeVisible (openFolder);
    }

    void resized() override
    {
        scale.setBounds (220, 20, 120, 26);
        waves.setBounds (220, 62, 260, 26);
        openFolder.setBounds (220, 104, 200, 26);
    }

    void paint (juce::Graphics& g) override
    {
        g.setColour (colours::text);
        g.setFont (uiFont (14.0f));
        g.drawText (T8 ("Größe der Oberfläche"), 20, 20, 190, 26, juce::Justification::centredLeft);
        g.drawText ("Farben der Wellenformen", 20, 62, 190, 26, juce::Justification::centredLeft);
        g.drawText ("Einstellungen und Logs", 20, 104, 190, 26, juce::Justification::centredLeft);
        g.setColour (colours::dimText);
        g.drawFittedText (T8 ("Tastatur:  F11 Vollbild (Esc beendet)  ·  Strg+1 vier Decks  ·  Strg+2 Mixer  ·  Strg+3 Effekte  ·  Strg+4 Bibliothek  ·  Strg+5 Video  ·  Strg+6 Titelanzeige  ·  Strg+7 Videoausgabe"),
                          getLocalBounds().reduced (20).withTrimmedTop (132).removeFromTop (60), juce::Justification::topLeft, 3);
    }

    juce::File file;
    juce::ComboBox scale;
    BoundChoice waves;
    juce::TextButton openFolder { T8 ("Ordner öffnen") };
    ControlRegistry::Subscription subscription;
};

/** Wird aus der Registry erzeugt und kann daher nicht vom tatsächlichen Stand abweichen. */
struct StatusPage : juce::Component, juce::ListBoxModel
{
    explicit StatusPage (const ControlRegistry& registry)
    {
        std::map<int, std::pair<int, int>> phases;
        for (auto& c : registry.all())
        {
            auto& [done, total] = phases[c->spec.phase];
            done += c->isImplemented() ? 1 : 0;
            ++total;
        }
        for (auto& [phase, count] : phases)
        {
            rows.add ({ "PHASE " + juce::String (phase) + ":  " + juce::String (count.first) + " von " + juce::String (count.second) + T8 (" Bedienelementen funktionsfähig"), 2 });
            for (auto& c : registry.all())
                if (c->spec.phase == phase)
                    rows.add ({ c->spec.name, c->isImplemented() ? 1 : 0 });
        }
        list.setModel (this);
        list.setRowHeight (22);
        addAndMakeVisible (list);
    }

    void resized() override { list.setBounds (getLocalBounds().reduced (8)); }
    int getNumRows() override { return rows.size(); }

    void paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool) override
    {
        if (! juce::isPositiveAndBelow (row, rows.size()))
            return;
        const auto& [text, state] = rows.getReference (row);
        if (state == 2)
        {
            g.setColour (colours::raised);
            g.fillRect (0, 0, w, h);
        }
        g.setColour (state == 0 ? colours::dimText : colours::text);
        g.setFont (uiFont (13.0f, state == 2));
        g.drawText (text, 10, 0, w - 130, h, juce::Justification::centredLeft);
        if (state != 2)
        {
            g.setColour (state == 1 ? colours::accent : colours::warning.withAlpha (0.7f));
            g.drawText (state == 1 ? "fertig" : "nicht implementiert", w - 140, 0, 130, h, juce::Justification::centredRight);
        }
    }

    struct Row { juce::String text; int state; };
    juce::Array<Row> rows;
    juce::ListBox list;
};
}

SettingsView::SettingsView (ControlRegistry& r, AudioServices& audio, const juce::File& file)
{
    const auto bg = colours::panel;
    tabs.addTab (T8 ("Oberfläche"), bg, new InterfacePage (r, file), true);
    tabs.addTab ("Audio", bg, new AudioSettingsPage (r, audio), true);
    tabs.addTab ("Bibliothek", bg, new LibraryPage (audio.library), true);
    tabs.addTab ("Titelanzeige", bg, new NowPlayingPage (r, audio.nowPlaying), true);
    tabs.addTab ("Video", bg, new VideoPage (r, audio.video), true);
    tabs.addTab ("MIDI & Controller", bg, new ControllerPage (r, audio.controllers), true);
    tabs.addTab ("Funktionsstatus", bg, new StatusPage (r), true);
    addAndMakeVisible (tabs);
    tabs.setColour (juce::TabbedComponent::backgroundColourId, bg);
    tabs.setColour (juce::TabbedComponent::outlineColourId, colours::outline);
    setSize (760, 560);
}

void SettingsView::paint (juce::Graphics& g) { g.fillAll (colours::background); }
void SettingsView::resized() { tabs.setBounds (getLocalBounds()); }
}
