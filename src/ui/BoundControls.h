#pragma once
#include <juce_gui_basics/juce_gui_basics.h>
#include "core/ControlRegistry.h"

namespace dj
{
/** Rahmen im Lernmodus: 0 frei, 1 belegt, 2 ausgewählt. */
void drawLearnFrame (juce::Graphics&, juce::Rectangle<int>, int state);

/** Tooltip inkl. Hinweis, falls das Control noch keine Funktion hat. */
juce::String describeControl (const Control&);

/** Taste, die fest mit einem Control verbunden ist. Ohne Implementierung bleibt sie deaktiviert. */
class BoundButton : public juce::TextButton
{
public:
    BoundButton (ControlRegistry&, const juce::String& id, const juce::String& text, juce::Colour onColour);

    /** Leuchtet ab jetzt nach diesem Zustand statt nach dem Wert des Controls. */
    void setLit (bool);
    std::function<void()> onRightClick;
    void mouseDown (const juce::MouseEvent&) override;
    void paintButton (juce::Graphics&, bool over, bool down) override;
    void mouseDrag (const juce::MouseEvent& e) override { if (! rightClick) TextButton::mouseDrag (e); }
    void mouseUp (const juce::MouseEvent& e) override   { if (! rightClick) TextButton::mouseUp (e); }

private:
    void clicked() override;
    void buttonStateChanged() override;

    ControlRegistry& registry;
    Control& control;
    bool litExternally = false, rightClick = false, pressed = false;
    ControlRegistry::Subscription subscription;
};

/** Auswahlliste für ein Control mit festen Stufen. */
class BoundChoice : public juce::ComboBox
{
public:
    BoundChoice (ControlRegistry&, const juce::String& id, const juce::StringArray& names);
    void mouseDown (const juce::MouseEvent&) override;
    void paintOverChildren (juce::Graphics&) override;
private:
    ControlRegistry& registry;
    Control& control;
    ControlRegistry::Subscription subscription;
};

/** Regler, der fest mit einem Control verbunden ist; bei Drehreglern mit Beschriftung darunter. */
class BoundSlider : public juce::Component
{
public:
    enum class Style { knob, vertical, horizontal };
    BoundSlider (ControlRegistry&, const juce::String& id, const juce::String& label, juce::Colour, Style);
    void setLabel (const juce::String& text) { if (label != text) { label = text; repaint(); } }

    void resized() override;
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;

private:
    /** Leitet Klicks im Lernmodus an die Auswahl um. */
    struct LearnSlider : juce::Slider
    {
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDrag (const juce::MouseEvent& e) override { if (! learning) Slider::mouseDrag (e); }
        void mouseUp (const juce::MouseEvent& e) override   { if (! learning) Slider::mouseUp (e); }
        void mouseDoubleClick (const juce::MouseEvent& e) override { if (! learning) Slider::mouseDoubleClick (e); }
        ControlRegistry* registry = nullptr;
        Control* control = nullptr;
        bool learning = false;
    };

    juce::String label;
    LearnSlider slider;
    ControlRegistry::Subscription subscription;
};
}
