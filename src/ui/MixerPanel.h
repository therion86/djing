#pragma once
#include "BoundControls.h"
#include "LevelMeter.h"
#include "audio/MixerEngine.h"

namespace dj
{
class MixerPanel : public juce::Component
{
public:
    MixerPanel (ControlRegistry&, MixerEngine&);
    ~MixerPanel() override;
    void setFourDecks (bool);
    void paint (juce::Graphics&) override;
    void resized() override;
    void updateMeters();

private:
    struct Strip;
    MixerEngine& engine;
    std::vector<std::unique_ptr<Strip>> strips;
    BoundSlider master, booth, phones, cueMix, curve, crossfader;
    BoundButton limiter;
    LevelMeter masterLeft, masterRight;
    bool fourDecks = false, external = false;
    juce::VBlankAttachment vblank { this, [this] { updateMeters(); } };
};
}
