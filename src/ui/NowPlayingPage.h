#pragma once
#include "BoundControls.h"
#include "core/Text.h"
#include "video/NowPlaying.h"

namespace dj
{
/** Einstellungen der Titelanzeige auf dem zweiten Bildschirm. */
class NowPlayingPage : public juce::Component
{
public:
    NowPlayingPage (ControlRegistry&, NowPlaying&);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void change (std::function<void (OutputLook&)>);
    void chooseBackground();
    void showBackground();

    NowPlaying& output;
    BoundButton on;
    juce::ComboBox monitor, fit, position, colour, layout;
    juce::TextButton refresh { "Neu suchen" }, choose { T8 ("Wählen ...") }, remove { "Entfernen" }, sample { "Beispieltext" };
    juce::Label background;
    juce::Slider dim, size;
    juce::ToggleButton cover { "Cover anzeigen" };
    std::vector<MonitorInfo> monitors;
    std::unique_ptr<juce::FileChooser> chooser;
};
}
