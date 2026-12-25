#include "BoundControls.h"
#include "Theme.h"

namespace dj
{
juce::String describeControl (const Control& c)
{
    return c.isImplemented() ? c.spec.name
                             : c.spec.name + T8 ("\nNoch nicht verfügbar – geplant für Phase ") + juce::String (c.spec.phase);
}

/** Rahmen im Lernmodus: blass = frei, kräftig = belegt, gefüllt = ausgewählt. */
void drawLearnFrame (juce::Graphics& g, juce::Rectangle<int> area, int state)
{
    const auto r = area.toFloat().reduced (1.0f);
    g.setColour (colours::warning.withAlpha (state == 0 ? 0.35f : 1.0f));
    g.drawRoundedRectangle (r, 3.0f, state == 2 ? 3.0f : 1.5f);
    if (state == 2)
    {
        g.setColour (colours::warning.withAlpha (0.35f));
        g.fillRoundedRectangle (r, 3.0f);
    }
}

BoundButton::BoundButton (ControlRegistry& r, const juce::String& id, const juce::String& text, juce::Colour onColour)
    : TextButton (text), registry (r), control (r.get (id))
{
    setColour (buttonOnColourId, onColour);
    setTooltip (describeControl (control));
    setEnabled (control.isImplemented());
    setWantsKeyboardFocus (false);
    // Der Zustand kommt immer aus der Registry, nicht vom Button selbst.
    const bool shows = control.spec.kind != ControlKind::stepped;
    if (control.isImplemented() && shows)
        setToggleState (control.isOn(), juce::dontSendNotification);
    subscription = r.subscribe (id, [this, shows] (double v) { if (shows && ! litExternally) setToggleState (v >= 0.5, juce::dontSendNotification); });
}

void BoundButton::clicked()
{
    if (control.spec.kind == ControlKind::toggle)
        control.toggle();
    else if (control.spec.kind == ControlKind::stepped)
        control.set (control.get() + 1.0 > control.spec.max ? control.spec.min : control.get() + 1.0);
}

void BoundButton::setLit (bool lit)
{
    litExternally = true;
    setToggleState (lit, juce::dontSendNotification);
}

void BoundButton::mouseDown (const juce::MouseEvent& e)
{
    rightClick = e.mods.isPopupMenu();
    if (const auto learn = registry.getLearnMode(); learn != nullptr && isEnabled() && control.spec.id != "controller.learn")
    {
        rightClick = true;          // Ziehen und Loslassen ebenfalls schlucken
        learn->select (control);
        return;
    }
    if (! rightClick) TextButton::mouseDown (e);
    else if (onRightClick && isEnabled()) onRightClick();
}

void BoundButton::buttonStateChanged()
{
    // Wird auch beim Aufleuchten gerufen. Nur die eigene Maustaste zählt, sonst ließe der Button gehaltene Tasten und Controller los.
    if (control.spec.kind == ControlKind::trigger && isEnabled() && isDown() != pressed)
    {
        pressed = isDown();
        control.set (pressed ? 1.0 : 0.0);
    }
}

void BoundButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    TextButton::paintButton (g, over, down);
    if (const auto learn = registry.getLearnMode(); learn != nullptr && isEnabled() && control.spec.id != "controller.learn")
        drawLearnFrame (g, getLocalBounds(), learn->state (control));
}

BoundChoice::BoundChoice (ControlRegistry& r, const juce::String& id, const juce::StringArray& names) : registry (r), control (r.get (id))
{
    addItemList (names, 1);
    setSelectedId (juce::roundToInt (control.get()) + 1, juce::dontSendNotification);
    setTooltip (describeControl (control));
    setEnabled (control.isImplemented());
    onChange = [this] { control.set (getSelectedId() - 1); };
    subscription = r.subscribe (id, [this] (double v) { setSelectedId (juce::roundToInt (v) + 1, juce::dontSendNotification); });
}

void BoundChoice::mouseDown (const juce::MouseEvent& e)
{
    if (const auto learn = registry.getLearnMode()) learn->select (control);
    else                                            ComboBox::mouseDown (e);
}

void BoundChoice::paintOverChildren (juce::Graphics& g)
{
    if (const auto learn = registry.getLearnMode()) drawLearnFrame (g, getLocalBounds(), learn->state (control));
}

void BoundSlider::LearnSlider::mouseDown (const juce::MouseEvent& e)
{
    const auto learn = registry->getLearnMode();
    learning = learn != nullptr;
    if (! learning)       Slider::mouseDown (e);
    else if (isEnabled()) learn->select (*control);
}

void BoundSlider::paintOverChildren (juce::Graphics& g)
{
    if (const auto learn = slider.registry->getLearnMode(); learn != nullptr && slider.isEnabled())
        drawLearnFrame (g, getLocalBounds(), learn->state (*slider.control));
}

BoundSlider::BoundSlider (ControlRegistry& r, const juce::String& id, const juce::String& text, juce::Colour colour, Style style)
    : label (text)
{
    auto& control = r.get (id);
    slider.registry = &r;
    slider.control = &control;
    slider.setSliderStyle (style == Style::knob     ? juce::Slider::RotaryHorizontalVerticalDrag
                         : style == Style::vertical ? juce::Slider::LinearVertical : juce::Slider::LinearHorizontal);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, true, 0, 0);
    slider.setRange (control.spec.min, control.spec.max);
    slider.setDoubleClickReturnValue (true, control.spec.defaultValue);
    slider.setColour (juce::Slider::rotarySliderFillColourId, colour);
    slider.setColour (juce::Slider::thumbColourId, colour);
    slider.setValue (control.get(), juce::dontSendNotification);
    slider.setTooltip (describeControl (control));
    slider.setEnabled (control.isImplemented());
    slider.setWantsKeyboardFocus (false);
    slider.onValueChange = [this, &control] { control.set (slider.getValue()); };
    subscription = r.subscribe (id, [this] (double v) { slider.setValue (v, juce::dontSendNotification); });
    addAndMakeVisible (slider);
}

void BoundSlider::resized()
{
    auto area = getLocalBounds();
    if (label.isNotEmpty())
        area.removeFromBottom (13);
    slider.setBounds (area);
}

void BoundSlider::paint (juce::Graphics& g)
{
    g.setColour (colours::dimText.withMultipliedAlpha (slider.isEnabled() ? 1.0f : 0.7f));
    g.setFont (uiFont (11.0f));
    g.drawText (label, getLocalBounds().removeFromBottom (13), juce::Justification::centred);
}
}
