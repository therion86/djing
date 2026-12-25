#pragma once
#include "Dsp.h"
#include "Track.h"
#include "core/ControlRegistry.h"

namespace dj
{
class KeyLock;

/**
    Wiedergabe eines Decks. Ablauf je Block im Audio-Thread:
    beginBlock() wertet Bedienung aus, follow() gleicht mit dem Tempo-Master ab, render() erzeugt Audio.
    Keine Sperren, keine Allokation.
*/
class DeckEngine
{
public:
    DeckEngine (ControlRegistry&, int deckIndex, const dsp::SincTables&);
    ~DeckEngine();

    // --- Message-Thread ---
    void setTrack (std::shared_ptr<Track>);
    void collectGarbage();      // gibt vom Audio-Thread ausgemusterte Tracks frei

    // --- beliebige Threads ---
    /** Sprung zu einem Frame; der letzte Wunsch gewinnt. */
    void seek (double frame) noexcept { seekRequest.store (juce::jmax (0.0, frame), std::memory_order_release); }

    /** Scratchen: Die Platte folgt der vorgegebenen Position hörbar (Jogwheel, Ziehen an der Wellenform). */
    void beginScratch (double frame) noexcept { scratchTarget.store (frame); scratchRequested.store (true); }
    void scratchTo (double frame) noexcept    { scratchTarget.store (frame); }
    void endScratch() noexcept                { scratchRequested.store (false); }

    /** Kurzes Anschieben oder Bremsen per Jogwheel, 0 = aus. */
    void setJogBend (double bend) noexcept    { jogBend.store (bend, std::memory_order_relaxed); }

    struct Position
    {
        double frame = 0.0, cueFrame = 0.0, framesPerSecond = 0.0, timeMs = 0.0;
        double tempo = 1.0;                             // eingestelltes Tempo ohne Bend
        double loopStart = -1.0, loopEnd = -1.0, loopActive = 0.0;
        double trackRate = 0.0;                         // Frames je Sekunde der Datei
    };
    Position getPosition() const noexcept;

    // --- Audio-Thread ---
    struct Beat { double bpm = 0.0, position = 0.0; bool running = false, steady = false; };

    void prepare (double deviceRate);
    void beginBlock() noexcept;
    Beat getBeat() const noexcept;
    void follow (const Beat* master) noexcept;          // nullptr = frei laufend
    void render (float* left, float* right, int numFrames) noexcept;
    void publishPosition() noexcept;

    bool isRunning() const noexcept      { return running; }
    bool takeSyncEngaged() noexcept      { return std::exchange (syncEngaged, false); }

private:
    using Handle = std::shared_ptr<Track>;
    struct Voice { double pos = 0.0, step = 0.0; float gain = 0.0f; };

    /** Erkennt Tastendrücke, auch wenn sie kürzer als ein Block waren. */
    struct Button
    {
        explicit Button (Control& c) : control (c), last (c.pressCount()) {}
        bool pressed() noexcept { const auto now = control.pressCount(); return std::exchange (last, now) != now; }
        bool held() const noexcept { return control.isOn(); }
        Control& control;
        std::uint32_t last;
    };

    void acceptPendingTrack() noexcept;
    void discardButtons() noexcept;
    void handleTempo() noexcept;
    void handleHotCues (bool wantPlay) noexcept;
    void handleLoops() noexcept;
    void handleSlip (double positionBefore) noexcept;
    void jumpTo (double frame) noexcept;
    void setRunning (bool) noexcept;
    void setLoop (double start, double end) noexcept;
    void clearLoop() noexcept;
    void writePitch() noexcept;
    bool readFrame (double pos, float& l, float& r) const noexcept;
    void applyKeyLock (float* left, float* right, int n, double startPos) noexcept;

    double bpm() const noexcept           { return track->meta.bpm.load (std::memory_order_relaxed); }
    double framesPerBeat() const noexcept { const double b = bpm(); return track->sampleRate * (b > 0.0 ? 60.0 / b : 0.5); }
    double beatAt (double frame) const noexcept { return (frame - track->meta.firstBeat.load (std::memory_order_relaxed) * track->sampleRate) / framesPerBeat(); }
    double frameOfBeat (double beat) const noexcept { return track->meta.firstBeat.load (std::memory_order_relaxed) * track->sampleRate + beat * framesPerBeat(); }
    bool quantizing() const noexcept      { return quantize.isOn() && bpm() > 0.0; }
    double snapped (double frame) const noexcept { return quantizing() ? juce::jmax (0.0, frameOfBeat (std::round (beatAt (frame)))) : frame; }

    Control &play, &sync, &keylock, &quantize, &slip, &pitch, &range, &bendDown, &bendUp, &loopActiveControl, &loopSize;
    Button cue, loopIn, loopOut, loopHalf, loopDouble, loopRoll, jumpBack, jumpForward, barBack, barForward;
    std::array<std::unique_ptr<Button>, 8> hotCues;

    const dsp::SincTables& tables;
    const dsp::SincTables::Table* table = nullptr;

    // Übergabe von Besitz ohne Sperre: pending = UI -> Audio, retired = Audio -> UI.
    std::atomic<Handle*> pending { nullptr };
    std::array<std::atomic<Handle*>, 8> retired {};
    Handle* current = nullptr;
    const Track* track = nullptr;

    std::atomic<double> seekRequest { -1.0 }, scratchTarget { 0.0 }, jogBend { 0.0 };
    std::atomic<bool> scratchRequested { false };

    Voice main, tail;
    float mainFade = 1.0f, startFade = 1.0f, crossFade = 1.0f;
    bool running = false, scratching = false;
    double cuePoint = 0.0, sampleRate = 48000.0, ratio = 1.0;

    Control* previewKey = nullptr;          // gehaltene Taste (Cue oder Hot Cue) beim Vorhören
    double previewReturn = 0.0;
    Control* slipCue = nullptr;             // gehaltener Hot Cue im Slip Mode

    double tempo = 1.0, rate = 1.0, rateTarget = 1.0, rateSmoothing = 1.0, lastPitch = 0.0;
    int lastRange = 0;
    double phaseOffset = 0.0;
    bool lastSync = false, syncEngaged = false, alignPending = false, following = false;

    double loopStart = -1.0, loopEnd = -1.0;
    bool loopActive = false, rolling = false;
    int lastLoopSize = 0;

    bool slipping = false;
    double slipPos = 0.0;

    double scratchSmooth = 0.0, scratchCoef = 0.0;

    std::unique_ptr<KeyLock> stretcher;

    static constexpr size_t numPublished = 9;
    std::atomic<std::uint32_t> sequence { 0 };
    std::array<std::atomic<double>, numPublished> published {};
};
}
