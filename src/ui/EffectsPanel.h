#pragma once
#include "BoundControls.h"

namespace dj
{
class EffectsPanel : public juce::Component
{
public:
    explicit EffectsPanel (ControlRegistry&);
    ~EffectsPanel() override;
    void setFourDecks (bool);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Unit;
    std::vector<std::unique_ptr<Unit>> units;
};
}
