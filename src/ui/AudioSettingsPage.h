#pragma once
#include "BoundControls.h"
#include "audio/AudioServices.h"

namespace dj
{
/** Treiber, Gerät, Format, Ausgangszuweisung für Internal/External Mixing und gespeicherte Setups. */
class AudioSettingsPage : public juce::Component, private juce::ChangeListener, private juce::Timer
{
public:
    AudioSettingsPage (ControlRegistry&, AudioServices&);
    ~AudioSettingsPage() override;
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    /** Ein Signal und sein Ausgangspaar. Die ersten drei gelten intern, die übrigen extern. */
    struct Output
    {
        juce::String name;
        juce::ComboBox pair;
        juce::TextButton test { "Testton" };
    };
    static constexpr int numInternal = 3, numOutputs = 7;

    void changeListenerCallback (juce::ChangeBroadcaster*) override { refresh(); }
    void timerCallback() override { repaint(); }
    void refresh();
    void apply (AudioDevices::Config);
    void assign (int output, int pair);
    static int& pairOf (AudioEngine::Routing&, int output);

    AudioServices& audio;
    juce::ComboBox setup, type, device, rate, buffer, mixing;
    juce::TextButton saveSetup { "Speichern" }, deleteSetup, rescan { "Neu suchen" }, reconnect { "Neu verbinden" }, panel { "ASIO-Panel" };
    std::array<Output, (size_t) numOutputs> outputs;
    BoundSlider ceiling;
    juce::Label ceilingValue;
    ControlRegistry::Subscription ceilingSubscription;
    juce::String error;
    std::vector<std::pair<juce::String, int>> labels;       // Text und y-Position
};
}
