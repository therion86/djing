#include "NowPlayingPage.h"
#include "Theme.h"

namespace dj
{
static const std::pair<const char*, juce::uint32> textColours[] { { "Weiß", 0xffffffff }, { "Gelb", 0xffffe14d }, { "Orange", 0xffff9a3c }, { "Rot", 0xffff5a5a },
                                                                  { "Pink", 0xffff6fd8 }, { "Violett", 0xffb78bff }, { "Blau", 0xff5cc4ff }, { "Türkis", 0xff2fe0c8 }, { "Grün", 0xff6fe87a } };

NowPlayingPage::NowPlayingPage (ControlRegistry& r, NowPlaying& n) : output (n), on (r, "nowplaying.on", "Anzeige ein/aus", colours::accent)
{
    const auto fillMonitors = [this]
    {
        monitors = MonitorInfo::all();
        monitor.clear (juce::dontSendNotification);
        const auto current = output.getMonitor();
        for (int i = 0; i < (int) monitors.size(); ++i)
        {
            monitor.addItem (monitors[(size_t) i].description(), i + 1);
            if (monitors[(size_t) i].name == current)
                monitor.setSelectedId (i + 1, juce::dontSendNotification);
        }
        monitor.setTextWhenNothingSelected (current.isEmpty() ? T8 ("kein zweiter Bildschirm") : "nicht angeschlossen");
    };
    fillMonitors();
    refresh.onClick = fillMonitors;
    monitor.onChange = [this] { if (const int i = monitor.getSelectedId() - 1; i >= 0) output.setMonitor (monitors[(size_t) i].name); };

    const auto look = output.getLook();
    choose.onClick = [this] { chooseBackground(); };
    remove.onClick = [this] { change ([] (auto& l) { l.background = juce::File(); }); };
    background.setFont (uiFont (13.0f));
    showBackground();

    fit.addItemList ({ T8 ("Bildschirm füllen (Ränder abschneiden)"), "Ganz zeigen (schwarze Balken)" }, 1);
    fit.setSelectedId (look.fill ? 1 : 2, juce::dontSendNotification);
    fit.onChange = [this] { change ([this] (auto& l) { l.fill = fit.getSelectedId() == 1; }); };

    layout.addItemList ({ "Zwei Zeilen: Interpret, darunter Titel", T8 ("Eine Zeile: Interpret – Titel") }, 1);
    layout.setSelectedId (look.singleLine ? 2 : 1, juce::dontSendNotification);
    layout.onChange = [this] { change ([this] (auto& l) { l.singleLine = layout.getSelectedId() == 2; }); };

    for (int v = 0; v < 3; ++v)
        for (int h = 0; h < 3; ++h)
            position.addItem (juce::StringArray { "Oben", "Mitte", "Unten" }[v] + " " + juce::StringArray { "links", "zentriert", "rechts" }[h], v * 3 + h + 1);
    position.setSelectedId (look.vertical * 3 + look.horizontal + 1, juce::dontSendNotification);
    position.onChange = [this] { change ([this] (auto& l) { l.vertical = (position.getSelectedId() - 1) / 3; l.horizontal = (position.getSelectedId() - 1) % 3; }); };

    for (int i = 0; i < (int) std::size (textColours); ++i)
    {
        colour.addItem (T8 (textColours[i].first), i + 1);
        if (juce::Colour (textColours[i].second) == look.textColour)
            colour.setSelectedId (i + 1, juce::dontSendNotification);
    }
    colour.onChange = [this] { change ([this] (auto& l) { l.textColour = juce::Colour (textColours[colour.getSelectedId() - 1].second); }); };

    const auto percent = [this] (juce::Slider& s, double min, double max, double value, double fallback)
    {
        s.setSliderStyle (juce::Slider::LinearHorizontal);
        s.setTextBoxStyle (juce::Slider::TextBoxRight, false, 56, 22);
        s.setRange (min, max, 1.0);
        s.setTextValueSuffix (" %");
        s.setValue (value * 100.0, juce::dontSendNotification);
        s.setDoubleClickReturnValue (true, fallback);
        s.setColour (juce::Slider::thumbColourId, colours::accent);
    };
    percent (dim, 0.0, 90.0, look.dim, 25.0);
    percent (size, 40.0, 200.0, look.textSize, 100.0);
    dim.onValueChange = [this] { change ([this] (auto& l) { l.dim = dim.getValue() * 0.01; }); };
    size.onValueChange = [this] { change ([this] (auto& l) { l.textSize = size.getValue() * 0.01; }); };
    cover.setToggleState (look.cover, juce::dontSendNotification);
    cover.onClick = [this] { change ([this] (auto& l) { l.cover = cover.getToggleState(); }); };
    sample.setTooltip (T8 ("Zeigt 8 Sekunden lang einen Beispieltext, solange nichts läuft"));
    sample.onClick = [this] { output.showSample(); };

    for (auto* c : std::initializer_list<juce::Component*> { &on, &monitor, &refresh, &background, &choose, &remove, &fit, &dim, &layout, &position, &colour, &size, &cover, &sample })
        addAndMakeVisible (c);
}

void NowPlayingPage::change (std::function<void (OutputLook&)> f)
{
    auto look = output.getLook();
    f (look);
    output.setLook (look);
    showBackground();
}

void NowPlayingPage::showBackground()
{
    const auto file = output.getLook().background;
    background.setText (file == juce::File() ? "keiner (schwarz)" : file.getFileName() + (file.existsAsFile() ? "" : " - nicht gefunden"), juce::dontSendNotification);
    background.setTooltip (file.getFullPathName());
    remove.setEnabled (file != juce::File());
}

void NowPlayingPage::chooseBackground()
{
    const auto current = output.getLook().background;
    chooser = std::make_unique<juce::FileChooser> (T8 ("Hintergrundbild oder -video wählen"), current != juce::File() ? current : juce::File::getSpecialLocation (juce::File::userMoviesDirectory),
                                                   "*.mp4;*.m4v;*.mov;*.wmv;*.avi;*.mkv;*.webm;*.jpg;*.jpeg;*.png;*.bmp;*.gif;*.tif;*.tiff;*.webp");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c)
    {
        if (const auto f = c.getResult(); f.existsAsFile())
            change ([f] (auto& l) { l.background = f; });
    });
}

void NowPlayingPage::resized()
{
    auto area = getLocalBounds().reduced (16, 12);
    const auto row = [&area] { auto r = area.removeFromTop (26); area.removeFromTop (7); return r.withTrimmedLeft (130); };
    auto r = row();
    on.setBounds (r.removeFromLeft (150));
    r.removeFromLeft (8);
    sample.setBounds (r.removeFromLeft (120));
    r = row();
    refresh.setBounds (r.removeFromRight (110));
    monitor.setBounds (r.withTrimmedRight (8));
    r = row();
    remove.setBounds (r.removeFromRight (90));
    r.removeFromRight (6);
    choose.setBounds (r.removeFromRight (90));
    background.setBounds (r.withTrimmedRight (6));
    fit.setBounds (row());
    dim.setBounds (row());
    layout.setBounds (row());
    position.setBounds (row());
    colour.setBounds (row());
    size.setBounds (row());
    cover.setBounds (row());
}

void NowPlayingPage::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().reduced (16, 12);
    g.setColour (colours::text);
    g.setFont (uiFont (14.0f));
    for (auto* name : { "Titelanzeige", "Bildschirm", "Hintergrund", "Anpassung", "Abdunkeln", "Text", "Position", "Textfarbe", "Textgröße", "Cover" })
    {
        g.drawText (T8 (name), area.removeFromTop (26).removeFromLeft (126), juce::Justification::centredLeft);
        area.removeFromTop (7);
    }
    g.setColour (colours::dimText);
    g.setFont (uiFont (13.0f));
    g.drawFittedText (T8 ("Videos laufen stumm in Dauerschleife. Angezeigt wird der Track, der gerade zu hören ist. Doppelklick auf die Anzeige schließt sie."),
                      area, juce::Justification::topLeft, 3);
}
}
