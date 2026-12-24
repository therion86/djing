#include "GridEditor.h"
#include "Theme.h"

namespace dj
{
GridEditor::GridEditor (AudioServices& a, int d) : audio (a), deck (d)
{
    bpm.setInputRestrictions (7, "0123456789.,");
    bpm.setJustification (juce::Justification::centred);
    bpm.setFont (uiFont (18.0f, true));
    bpm.setTooltip ("Tempo in BPM (30 bis 300), Eingabetaste bestätigt");
    bpm.onReturnKey = [this] { setBpm (bpm.getText().replaceCharacter (',', '.').getDoubleValue()); giveAwayKeyboardFocus(); };
    bpm.onEscapeKey = [this] { giveAwayKeyboardFocus(); };

    const auto current = [this] { const auto t = audio.loader.getTrack (deck); return t != nullptr ? t->meta.bpm.load() : 0.0; };
    half.onClick = [this, current] { setBpm (current() * 0.5); };
    twice.onClick = [this, current] { setBpm (current() * 2.0); };
    here.onClick = [this] { beatOneHere(); };
    here.setTooltip (T8 ("Setzt den ersten Schlag eines Taktes auf die aktuelle Position"));
    analyze.onClick = [this] { audio.loader.analyzeAgain (deck); };
    analyze.setTooltip (T8 ("Verwirft Handkorrekturen an Tempo und Grid"));
    tapButton.setTriggeredOnMouseDown (true);
    tapButton.setTooltip ("Mindestens viermal im Takt klicken");
    tapButton.onClick = [this] { tap(); };
    const double steps[] { -0.010, -0.001, 0.001, 0.010 };
    for (int i = 0; i < 4; ++i)
        shifts[i].onClick = [this, s = steps[i]] { shift (s); };

    for (auto* c : std::initializer_list<juce::Component*> { &bpm, &tapButton, &half, &twice, &here, &analyze, &shifts[0], &shifts[1], &shifts[2], &shifts[3] })
        addAndMakeVisible (c);
    setSize (290, 122);
    startTimerHz (10);
    timerCallback();
}

void GridEditor::paint (juce::Graphics& g)
{
    g.setColour (colours::dimText);
    g.setFont (uiFont (12.0f));
    g.drawText ("GRID", 6, 66, 34, 24, juce::Justification::centredLeft);
}

void GridEditor::resized()
{
    auto area = getLocalBounds().reduced (6);
    auto row = area.removeFromTop (28);
    bpm.setBounds (row.removeFromLeft (100));
    for (auto* b : { &half, &twice, &tapButton })
    {
        row.removeFromLeft (4);
        b->setBounds (row.removeFromLeft (b == &tapButton ? row.getWidth() : 44));
    }
    area.removeFromTop (4);
    row = area.removeFromTop (24);
    here.setBounds (row.removeFromLeft (row.getWidth() / 2 - 2));
    analyze.setBounds (row.withTrimmedLeft (4));
    area.removeFromTop (4);
    row = area.removeFromTop (24);
    row.removeFromLeft (38);
    for (int i = 0; i < 4; ++i)
        shifts[i].setBounds (row.removeFromLeft (row.getWidth() / (4 - i)).reduced (1, 0));
}

void GridEditor::timerCallback()
{
    const auto track = audio.loader.getTrack (deck);
    for (auto* c : getChildren())
        c->setEnabled (track != nullptr);
    if (track != nullptr && ! bpm.hasKeyboardFocus (true))
        if (const auto text = juce::String (track->meta.bpm.load(), 2); bpm.getText() != text)
            bpm.setText (text, false);
}

void GridEditor::setBpm (double value)
{
    const auto track = audio.loader.getTrack (deck);
    if (track == nullptr || value < 30.0 || value > 300.0)
        return;
    track->meta.bpm = value;
    track->meta.changed();
}

void GridEditor::shift (double seconds)
{
    if (const auto track = audio.loader.getTrack (deck))
    {
        track->meta.firstBeat = track->meta.firstBeat.load() + seconds;
        track->meta.changed();
    }
}

void GridEditor::beatOneHere()
{
    if (const auto track = audio.loader.getTrack (deck))
    {
        const auto p = audio.engine.deck (deck).getPosition();
        const double age = juce::jlimit (0.0, 100.0, juce::Time::getMillisecondCounterHiRes() - p.timeMs);
        track->meta.firstBeat = (p.frame + age * 0.001 * p.framesPerSecond) / track->sampleRate;
        track->meta.changed();
    }
}

void GridEditor::tap()
{
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    if (! taps.empty() && now - taps.back() > 2.0)
        taps.clear();
    taps.push_back (now);
    if (taps.size() < 4)
        return;
    // Getippt wird das gehörte Tempo, gespeichert das des unveränderten Tracks.
    const double heard = 60.0 * (double) (taps.size() - 1) / (taps.back() - taps.front());
    setBpm (std::round (heard / audio.engine.deck (deck).getPosition().tempo * 10.0) / 10.0);
}
}
