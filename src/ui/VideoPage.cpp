#include "VideoPage.h"
#include "MappingEditor.h"
#include "Theme.h"

namespace dj
{
VideoPage::VideoPage (ControlRegistry& r, VideoManager& v)
    : video (v), output (r, "video.output", "Ausgabe ein/aus", colours::accent), titles (r, "video.titles", "Titel im Videobild", colours::accent),
      sync (r, "video.sync", "Video folgt dem Song", colours::accent), quantize (r, "video.quantize", "Clips auf Beat starten", colours::accent)
{
    findMonitors.onClick = [this]
    {
        monitors = MonitorInfo::all();
        monitor.clear (juce::dontSendNotification);
        const auto current = video.getMonitor();
        for (int i = 0; i < (int) monitors.size(); ++i)
        {
            monitor.addItem (monitors[(size_t) i].description(), i + 1);
            if (monitors[(size_t) i].name == current) monitor.setSelectedId (i + 1, juce::dontSendNotification);
        }
        monitor.setTextWhenNothingSelected (current.isEmpty() ? T8 ("kein zweiter Bildschirm") : "nicht angeschlossen");
    };
    findMonitors.onClick();
    monitor.onChange = [this] { if (const int i = monitor.getSelectedId() - 1; i >= 0) video.setMonitor (monitors[(size_t) i].name); };
    // Breite Formate sind für mehrere Projektoren nebeneinander gedacht, hohe für Säulen und LED-Banner.
    static const juce::Point<int> sizes[] { { 1280, 720 }, { 1920, 1080 }, { 2560, 1440 }, { 3840, 2160 }, { 1024, 768 }, { 1280, 800 }, { 1920, 1200 }, { 2560, 720 }, { 3840, 1080 }, { 5760, 1080 }, { 1080, 1920 }, { 1080, 1080 } };
    const auto now = video.getSize();
    size.setTextWhenNothingSelected (juce::String (now.x) + " x " + juce::String (now.y));
    for (int i = 0; i < (int) std::size (sizes); ++i)
    {
        size.addItem (juce::String (sizes[i].x) + " x " + juce::String (sizes[i].y), i + 1);
        if (sizes[i] == now) size.setSelectedId (i + 1, juce::dontSendNotification);
    }
    size.onChange = [this] { if (const int i = size.getSelectedId() - 1; i >= 0) video.setSize (sizes[i].x, sizes[i].y); };
    mapping.onClick = [this, &r] { showMappingEditor (r, video, this); };

    chooseFallback.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (T8 ("Hintergrund für Songs ohne Video wählen"), video.getFallback() != juce::File() ? video.getFallback() : juce::File::getSpecialLocation (juce::File::userMoviesDirectory),
                                                       "*.mp4;*.m4v;*.mov;*.wmv;*.avi;*.mkv;*.webm;*.jpg;*.jpeg;*.png;*.bmp;*.gif");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& c) { if (c.getResult().existsAsFile()) video.setFallback (c.getResult()); });
    };
    removeFallback.onClick = [this] { video.setFallback ({}); };
    chooseFolder.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> (T8 ("Ordner mit Musikvideos wählen"), video.getVideoFolder() != juce::File() ? video.getVideoFolder() : juce::File::getSpecialLocation (juce::File::userMoviesDirectory));
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& c) { if (c.getResult().isDirectory()) video.setVideoFolder (c.getResult()); });
    };
    removeFolder.onClick = [this] { video.setVideoFolder ({}); };
    rescan.onClick = [this] { video.rescanFolder(); refresh(); };

    shift.setSliderStyle (juce::Slider::LinearHorizontal);
    shift.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 22);
    shift.setRange (-300.0, 300.0, 1.0);
    shift.setTextValueSuffix (" ms");
    shift.setValue (video.getShift(), juce::dontSendNotification);
    shift.setDoubleClickReturnValue (true, 0.0);
    shift.setColour (juce::Slider::thumbColourId, colours::accent);
    shift.setTooltip (T8 ("Positiv: Bild früher, z. B. wenn Beamer oder LED-Wand verzögern"));
    shift.onValueChange = [this] { video.setShift (shift.getValue()); };
    for (auto* l : { &fallback, &folder }) l->setFont (uiFont (13.0f));
    for (auto* c : std::initializer_list<juce::Component*> { &output, &titles, &sync, &quantize, &monitor, &size, &mapping, &fallback, &folder, &findMonitors, &chooseFallback, &removeFallback, &chooseFolder, &removeFolder, &rescan, &shift })
        addAndMakeVisible (c);
    video.addChangeListener (this);
    refresh();
}

void VideoPage::refresh()
{
    const auto f = video.getFallback(), d = video.getVideoFolder();
    fallback.setText (f == juce::File() ? "schwarz" : f.getFileName() + (f.existsAsFile() ? "" : " - nicht gefunden"), juce::dontSendNotification);
    fallback.setTooltip (f.getFullPathName());
    folder.setText (d == juce::File() ? "keiner" : d.getFileName() + (video.isScanning() ? " (wird gelesen ...)" : " (" + juce::String (video.getFolderCount()) + " Videos)"), juce::dontSendNotification);
    folder.setTooltip (d.getFullPathName());
    removeFallback.setEnabled (f != juce::File());
    removeFolder.setEnabled (d != juce::File());
    rescan.setEnabled (d != juce::File() && ! video.isScanning());
}

void VideoPage::resized()
{
    auto area = getLocalBounds().reduced (16, 12);
    const auto row = [&area] { auto r = area.removeFromTop (26); area.removeFromTop (9); return r.withTrimmedLeft (150); };
    const auto right = [] (juce::Rectangle<int>& r, juce::Component& c, int w) { c.setBounds (r.removeFromRight (w)); r.removeFromRight (6); };
    auto r = row();
    output.setBounds (r.removeFromLeft (150));
    r.removeFromLeft (8);
    titles.setBounds (r.removeFromLeft (150));
    r.removeFromLeft (8);
    mapping.setBounds (r);
    r = row();
    right (r, findMonitors, 110);
    monitor.setBounds (r);
    size.setBounds (row().withWidth (180));
    r = row();
    right (r, removeFallback, 90);
    right (r, chooseFallback, 90);
    fallback.setBounds (r);
    r = row();
    right (r, rescan, 110);
    right (r, removeFolder, 90);
    right (r, chooseFolder, 90);
    folder.setBounds (r);
    r = row();
    sync.setBounds (r.removeFromLeft (170));
    r.removeFromLeft (8);
    quantize.setBounds (r.removeFromLeft (170));
    shift.setBounds (row());
}

void VideoPage::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().reduced (16, 12);
    g.setColour (colours::text);
    g.setFont (uiFont (14.0f));
    for (auto* name : { "Videoausgabe", "Bildschirm", "Größe des Videobilds", "Songs ohne Video", "Ordner mit Videos", "Ablauf", "Bild zu Ton" })
    {
        g.drawText (T8 (name), area.removeFromTop (26).removeFromLeft (146), juce::Justification::centredLeft);
        area.removeFromTop (9);
    }
    g.setColour (colours::dimText);
    g.setFont (uiFont (13.0f));
    g.drawFittedText (T8 ("Zu jedem Song sucht Djing ein Video mit gleichem Namen: zuerst im Ordner des Songs, dann im Ordner mit Videos (\"Interpret - Titel\"). "
                          "Eigene Zuordnungen: Rechtsklick auf den Track, dann \"Videos\". Videos laufen immer stumm. Die Latenz des Audiogeräts wird automatisch ausgeglichen; "
                          "der Regler dient für Beamer und LED-Wände. Doppelklick auf die Ausgabe schließt sie."), area, juce::Justification::topLeft, 5);
}
}
