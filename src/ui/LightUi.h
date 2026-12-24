#pragma once
#include "BoundControls.h"
#include "Theme.h"

/** Kleine Helfer, die sich die Seiten des Lichtfensters teilen. */
namespace dj::lightui
{
constexpr int rowHeight = 26, gap = 6;

inline void prepare (juce::TextEditor& e, const juce::String& hint, int length, const juce::String& allowed = {})
{
    e.setFont (uiFont (14.0f));
    e.setTextToShowWhenEmpty (hint, colours::dimText);
    e.setInputRestrictions (length, allowed);
    e.setSelectAllWhenFocused (true);
}

inline void prepareHint (juce::Label& l)
{
    l.setFont (uiFont (13.0f));
    l.setColour (juce::Label::textColourId, colours::warning);
    l.setMinimumHorizontalScale (0.8f);
}

/** Rückfrage; schließt sich mit der Seite, die sie hält. */
[[nodiscard]] inline juce::ScopedMessageBox ask (juce::Component& owner, const juce::String& title, const juce::String& text, const juce::String& action, std::function<void()> confirmed)
{
    return juce::AlertWindow::showScopedAsync (juce::MessageBoxOptions().withIconType (juce::MessageBoxIconType::QuestionIcon).withTitle (title).withMessage (text)
                                                   .withButton (action, 1).withButton ("Abbrechen", 0).withAssociatedComponent (&owner),
                                               [confirmed = std::move (confirmed)] (int result) { if (result == 1) confirmed(); });
}
}
