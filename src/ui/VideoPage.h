#pragma once
#include "BoundControls.h"
#include "core/Text.h"
#include "video/VideoManager.h"

namespace dj
{
/** Einstellungen der Videoausgabe. */
class VideoPage : public juce::Component, private juce::ChangeListener
{
public:
    VideoPage (ControlRegistry&, VideoManager&);
    ~VideoPage() override { video.removeChangeListener (this); }
    void paint (juce::Graphics&) override;
    void resized() override;
private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void refresh();
    VideoManager& video;
    BoundButton output, titles, sync, quantize;
    juce::ComboBox monitor, size;
    std::vector<MonitorInfo> monitors;
    juce::Label fallback, folder;
    juce::TextButton mapping { "Projektionsmapping ..." }, findMonitors { "Neu suchen" }, chooseFallback { T8 ("Wählen ...") }, removeFallback { "Entfernen" }, chooseFolder { T8 ("Wählen ...") }, removeFolder { "Entfernen" }, rescan { "Neu einlesen" };
    juce::Slider shift;
    std::unique_ptr<juce::FileChooser> chooser;
};
}
