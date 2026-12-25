#pragma once
#include "WaveformView.h"
#include "audio/AudioServices.h"

namespace dj
{
/** Wellenformen der Decks direkt untereinander, für Übergänge.
    Alle laufen im selben Zeitmaßstab (Pitch eingerechnet): Bei gleichem Tempo liegen die Beats übereinander. */
class ParallelWaves : public juce::Component
{
public:
    explicit ParallelWaves (AudioServices&);
    /** Zwei Decks stehen immer da, C und D nur bei vier Decks und mit Track. */
    void setFourDecks (bool);
    void update();
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

private:
    struct Row
    {
        std::unique_ptr<WaveformView> wave;
        std::shared_ptr<Track> track;
        juce::String bpm;
        bool playing = false, master = false, shown = false;
    };
    static constexpr int labelWidth = 62;
    AudioServices& audio;
    std::array<Row, (size_t) AudioEngine::numDecks> rows;
    bool fourDecks = false;
    int zoom = 3;
    juce::VBlankAttachment vblank { this, [this] { update(); } };
};
}
