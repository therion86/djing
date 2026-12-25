#pragma once
#include "LightUi.h"
#include "light/Phaser.h"

namespace dj
{
/** Verlauf eines Phasers als Kurve über einen Umlauf (bei Sound: von leise nach laut).
    Punkte ziehen ändert Wert und Zeitpunkt, Doppelklick setzt einen Zwischenpunkt, die Zeitleiste darunter teilt Schritte und Überblendungen ein. */
class CurveEditor : public juce::Component, public juce::SettableTooltipClient
{
public:
    CurveEditor();
    void set (const light::Phaser&, int selectedStep);
    /** 0..1: Stand der ersten Lampe. */
    void setPlayhead (double);

    std::function<void (int step)> onSelect;
    /** final = false während des Ziehens. */
    std::function<void (const std::function<void (light::Phaser&)>& edit, bool final)> onChange;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = {}; repaint(); }
    void mouseDoubleClick (const juce::MouseEvent&) override;

    /** Lage eines Punkts der gewählten Funktion, auch für Tests. */
    juce::Point<float> pointAt (int step) const;
    int getParameter() const { return parameter; }

private:
    enum class Part { none, point, border, fade, name };
    struct Grip { Part part = Part::none; int index = -1; bool operator== (const Grip&) const = default; };
    Grip gripAt (juce::Point<float>) const;
    juce::Rectangle<float> plot() const, rail() const;
    std::vector<std::pair<int, juce::Rectangle<float>>> names() const;
    bool bySound() const { return phaser.drive != light::Drive::beat; }
    double lowest (int p) const;
    double endOf (int step) const;              // 0..1
    double valueAt (float y) const;
    float yOf (int p, double value) const;
    float xOf (double t) const { return plot().getX() + (float) t * plot().getWidth(); }
    double snapped (double t) const;
    void menu (int step);

    light::Phaser phaser;
    int selected = 0, parameter = 0;
    double playhead = -1.0;
    Grip grip, hover;
    juce::Point<float> grabOffset;
    bool moved = false;
};
}
