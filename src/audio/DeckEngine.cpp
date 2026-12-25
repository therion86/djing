#include "DeckEngine.h"
#include "KeyLock.h"
#include "core/ControlCatalog.h"
#include "core/Musical.h"

namespace dj
{
DeckEngine::DeckEngine (ControlRegistry& r, int d, const dsp::SincTables& t)
    : play (r.get (deckId (d, "play"))), sync (r.get (deckId (d, "sync"))), keylock (r.get (deckId (d, "keylock"))),
      quantize (r.get (deckId (d, "quantize"))), slip (r.get (deckId (d, "slip"))), pitch (r.get (deckId (d, "pitch"))),
      range (r.get (deckId (d, "range"))), bendDown (r.get (deckId (d, "bend.down"))), bendUp (r.get (deckId (d, "bend.up"))),
      loopActiveControl (r.get (deckId (d, "loop.active"))), loopSize (r.get (deckId (d, "loop.size"))),
      cue (r.get (deckId (d, "cue"))), loopIn (r.get (deckId (d, "loop.in"))), loopOut (r.get (deckId (d, "loop.out"))),
      loopHalf (r.get (deckId (d, "loop.half"))), loopDouble (r.get (deckId (d, "loop.double"))), loopRoll (r.get (deckId (d, "loop.roll"))),
      jumpBack (r.get (deckId (d, "jump.back"))), jumpForward (r.get (deckId (d, "jump.forward"))),
      barBack (r.get (deckId (d, "bar.back"))), barForward (r.get (deckId (d, "bar.forward"))),
      tables (t), table (&t.forRatio (1.0)), stretcher (std::make_unique<KeyLock>())
{
    for (int i = 0; i < numHotCues; ++i)
        hotCues[(size_t) i] = std::make_unique<Button> (r.get (deckId (d, "hotcue." + juce::String (i + 1))));
    lastRange = (int) range.get();
    lastLoopSize = (int) loopSize.get();
}

// Erst zerstören, wenn kein Audio-Callback mehr läuft.
DeckEngine::~DeckEngine()
{
    collectGarbage();
    delete pending.exchange (nullptr);
    delete current;
}

void DeckEngine::setTrack (std::shared_ptr<Track> newTrack)
{
    jassert (newTrack != nullptr);
    seekRequest.store (-1.0);
    scratchRequested.store (false);
    delete pending.exchange (new Handle (std::move (newTrack)), std::memory_order_acq_rel);
}

void DeckEngine::collectGarbage()
{
    for (auto& slot : retired)
        delete slot.exchange (nullptr, std::memory_order_acq_rel);
}

void DeckEngine::prepare (double sr)
{
    sampleRate = sr;
    startFade = (float) (1.0 / (0.001 * sr));     // kurz, damit der erste Schlag knackig bleibt
    crossFade = (float) (1.0 / (0.004 * sr));
    rateSmoothing = 1.0 - std::exp (-1.0 / (0.005 * sr));
    scratchCoef = 1.0 - std::exp (-1.0 / (0.007 * sr));
    tail.gain = 0.0f;
    stretcher->prepare (sr);
    if (track != nullptr)
        ratio = track->sampleRate / sampleRate;
}

void DeckEngine::discardButtons() noexcept
{
    for (auto* b : { &cue, &loopIn, &loopOut, &loopHalf, &loopDouble, &loopRoll, &jumpBack, &jumpForward, &barBack, &barForward })
        b->pressed();
    for (auto& h : hotCues)
        h->pressed();
}

void DeckEngine::acceptPendingTrack() noexcept
{
    if (pending.load (std::memory_order_relaxed) == nullptr)
        return;

    std::atomic<Handle*>* freeSlot = nullptr;
    for (auto& slot : retired)
        if (slot.load (std::memory_order_acquire) == nullptr) { freeSlot = &slot; break; }
    if (freeSlot == nullptr)
        return;     // UI hat noch nicht aufgeräumt; nächster Block

    if (auto* next = pending.exchange (nullptr, std::memory_order_acq_rel))
    {
        freeSlot->store (current, std::memory_order_release);
        current = next;
        track = next->get();
        ratio = track->sampleRate / sampleRate;
        cuePoint = track->meta.cue.load() * track->sampleRate;
        main = tail = {};
        main.pos = cuePoint;
        running = scratching = slipping = rolling = alignPending = false;
        previewKey = slipCue = nullptr;
        loopStart = loopEnd = -1.0;
        loopActive = false;
        loopActiveControl.set (0.0);
        stretcher->mix = 0.0f;
        stretcher->valid = 0;
        play.set (0.0);
        discardButtons();
    }
}

void DeckEngine::jumpTo (double frame) noexcept
{
    if (running)
    {
        tail = main;
        mainFade = crossFade;
    }
    else
    {
        mainFade = startFade;
    }
    main.pos = juce::jlimit (0.0, (double) track->totalFrames(), frame);
    main.gain = 0.0f;
}

void DeckEngine::setRunning (bool shouldRun) noexcept
{
    if (running == shouldRun)
        return;
    if (running)
        tail = main;
    main.gain = 0.0f;
    mainFade = startFade;
    running = shouldRun;
    if (running)
    {
        alignPending = true;
        rate = rateTarget;
    }
    else
    {
        slipping = false;
    }
}

void DeckEngine::setLoop (double start, double end) noexcept
{
    loopStart = start;
    loopEnd = end;
    loopActive = true;
    loopActiveControl.set (1.0);
    if (main.pos >= loopEnd)
        jumpTo (loopStart + std::fmod (main.pos - loopStart, loopEnd - loopStart));
}

void DeckEngine::clearLoop() noexcept
{
    loopActive = false;
    loopActiveControl.set (0.0);
}

void DeckEngine::writePitch() noexcept
{
    pitch.set ((tempo - 1.0) / pitchRanges[(size_t) lastRange]);
    lastPitch = pitch.get();
}

void DeckEngine::handleTempo() noexcept
{
    // Anderer Bereich: Tempo bleibt, nur die Reglerstellung wandert.
    if (const int r = (int) range.get(); r != lastRange)
    {
        lastRange = r;
        writePitch();
    }
    if (const double p = pitch.get(); ! juce::exactlyEqual (p, lastPitch))
    {
        lastPitch = p;
        tempo = 1.0 + p * pitchRanges[(size_t) lastRange];
    }

    const bool s = sync.isOn();
    if (s && ! lastSync)
        syncEngaged = alignPending = true;
    lastSync = s;
}

void DeckEngine::handleHotCues (bool wantPlay) noexcept
{
    for (size_t i = 0; i < hotCues.size(); ++i)
    {
        auto& button = *hotCues[i];
        if (! button.pressed())
            continue;

        auto& stored = track->meta.hotCues[i];
        if (stored.load() < 0.0)
        {
            stored.store (snapped (std::floor (main.pos)) / track->sampleRate);
            track->meta.changed();
            continue;
        }

        const double target = stored.load() * track->sampleRate;
        if (running && previewKey == nullptr)
        {
            clearLoop();
            // Quantisiert: Der Abstand zum Beat bleibt erhalten, der Mix läuft im Takt weiter.
            const double offset = quantizing() ? main.pos - frameOfBeat (std::round (beatAt (main.pos))) : 0.0;
            if (slip.isOn())
                slipCue = &button.control;
            jumpTo (juce::jmax (0.0, target + offset));
        }
        else if (! wantPlay)
        {
            setRunning (false);
            main.pos = target;
            previewKey = &button.control;
            previewReturn = target;
        }
    }
}

void DeckEngine::handleLoops() noexcept
{
    if (loopIn.pressed())
    {
        clearLoop();
        loopStart = snapped (main.pos);
        loopEnd = -1.0;
    }
    if (loopOut.pressed() && loopStart >= 0.0)
        if (const double end = snapped (main.pos); end - loopStart > 32.0)
            setLoop (loopStart, end);

    if (loopHalf.pressed())   loopSize.set (loopSize.get() - 1.0);
    if (loopDouble.pressed()) loopSize.set (loopSize.get() + 1.0);
    if (const int size = (int) loopSize.get(); size != lastLoopSize)
    {
        const double factor = std::exp2 (size - lastLoopSize);
        lastLoopSize = size;
        if (loopActive && (loopEnd - loopStart) * factor > 32.0)
            setLoop (loopStart, loopStart + (loopEnd - loopStart) * factor);
    }
    const double length = loopBeats (lastLoopSize) * framesPerBeat();

    if (loopActiveControl.isOn() != loopActive)
    {
        if (loopActive)
        {
            loopActive = false;
        }
        else
        {
            const double start = snapped (main.pos);
            setLoop (start, start + length);
        }
    }

    if (loopRoll.pressed() && running)
    {
        // Auf das Raster der Loop-Länge (höchstens ein Beat) zurückgehen, damit der Roll im Takt liegt.
        const double grid = juce::jmin (1.0, loopBeats (lastLoopSize));
        const double start = quantizing() ? frameOfBeat (std::floor (beatAt (main.pos) / grid) * grid) : main.pos;
        rolling = true;
        setLoop (juce::jmax (0.0, start), juce::jmax (0.0, start) + length);
    }
    if (rolling && ! loopRoll.held())
    {
        rolling = false;
        clearLoop();
    }

    // Beat Jump springt um die Loop-Länge, die Takttasten immer um vier Beats.
    const auto direction = [] (Button& forward, Button& back) { return (forward.pressed() ? 1 : 0) - (back.pressed() ? 1 : 0); };
    const double jump = direction (jumpForward, jumpBack) * length + direction (barForward, barBack) * 4.0 * framesPerBeat();
    if (std::abs (jump) > 0.0)
    {
        const double target = juce::jmax (0.0, main.pos + jump);
        if (loopActive)
        {
            const double moved = target - main.pos;
            loopStart = juce::jmax (0.0, loopStart + moved);
            loopEnd = juce::jmax (loopStart + 32.0, loopEnd + moved);
        }
        jumpTo (target);
    }
}

void DeckEngine::handleSlip (double positionBefore) noexcept
{
    if (slipCue != nullptr && ! slipCue->isOn())
        slipCue = nullptr;

    const bool wanted = running && (rolling || (slip.isOn() && (loopActive || slipCue != nullptr || scratching)));
    if (wanted && ! slipping)
    {
        slipping = true;
        slipPos = positionBefore;
    }
    else if (! wanted && slipping)
    {
        slipping = false;
        if (running)
            jumpTo (slipPos);
    }
}

void DeckEngine::beginBlock() noexcept
{
    acceptPendingTrack();
    if (track == nullptr)
    {
        if (play.isOn()) play.set (0.0);
        if (loopActiveControl.isOn()) loopActiveControl.set (0.0);
        seekRequest.store (-1.0, std::memory_order_relaxed);
        handleTempo();
        discardButtons();
        return;
    }

    const double before = main.pos, end = (double) track->totalFrames();
    handleTempo();

    if (const double target = seekRequest.exchange (-1.0, std::memory_order_acq_rel); target >= 0.0)
    {
        if (loopActive && (target < loopStart || target >= loopEnd))
            clearLoop();
        jumpTo (juce::jmin (target, end));
        alignPending = true;
    }

    if (const bool requested = scratchRequested.load(); requested != scratching)
    {
        scratching = requested;
        if (scratching)
        {
            scratchSmooth = main.pos;
            main.gain = juce::jmax (main.gain, 0.0f);
            mainFade = startFade;
        }
        else
        {
            main.pos = juce::jlimit (0.0, end, main.pos);
            rate = rateTarget;
            alignPending = true;
            if (! running)
            {
                tail = main;
                main.gain = 0.0f;
            }
        }
    }

    bool wantPlay = play.isOn();
    const bool cuePressed = cue.pressed();
    if (cuePressed && previewKey == nullptr)
    {
        if (wantPlay || running)
        {
            // Laufendes Deck: zurück zum Cue-Punkt und anhalten.
            play.set (0.0);
            wantPlay = false;
            clearLoop();
            setRunning (false);
            main.pos = cuePoint;
        }
        else
        {
            if (std::abs (main.pos - cuePoint) >= 1.0)
            {
                cuePoint = main.pos = snapped (std::floor (main.pos));
                track->meta.cue.store (cuePoint / track->sampleRate);
                track->meta.changed();
            }
            previewKey = &cue.control;      // Vorhören, solange die Taste gehalten wird; Loslassen kehrt zum Cue-Punkt zurück
            previewReturn = cuePoint;
        }
    }

    handleHotCues (wantPlay);

    if (previewKey != nullptr && (wantPlay || ! previewKey->isOn()))
    {
        previewKey = nullptr;
        if (! wantPlay)
        {
            setRunning (false);
            main.pos = previewReturn;
        }
    }

    if (wantPlay && ! running && main.pos >= end)
        main.pos = cuePoint < end ? cuePoint : 0.0;

    const bool wasRunning = running;
    setRunning (wantPlay || previewKey != nullptr);
    if (previewKey != nullptr && ! wasRunning)
        alignPending = false;               // Vorhören startet exakt am Punkt

    handleLoops();
    handleSlip (before);
}

DeckEngine::Beat DeckEngine::getBeat() const noexcept
{
    if (track == nullptr)
        return {};
    return { bpm() * tempo, beatAt (main.pos), running, running && ! scratching };
}

void DeckEngine::follow (const Beat* master) noexcept
{
    double correction = 0.0;
    following = false;

    if (master != nullptr && track != nullptr && sync.isOn() && bpm() > 0.0 && master->bpm > 0.0)
    {
        // Halbes/doppeltes Tempo zulassen, z. B. 87 zu 174 BPM.
        double factor = 1.0;
        for (const double f : { 0.5, 2.0 })
            if (std::abs (std::log (master->bpm * f / bpm())) < std::abs (std::log (master->bpm * factor / bpm())))
                factor = f;

        following = true;
        tempo = master->bpm * factor / bpm();
        writePitch();

        if (running && ! scratching && master->steady && ! slipping)
        {
            const auto wrap = [] (double e) { return e - std::round (e); };
            const double error = wrap (master->position * factor - beatAt (main.pos));
            if (alignPending)
            {
                double target = main.pos + error * framesPerBeat();
                if (target < 0.0)
                    target += framesPerBeat();
                if (std::abs (target - main.pos) > 1.0)
                    jumpTo (target);
                phaseOffset = 0.0;
            }
            else if (bendUp.isOn() || bendDown.isOn() || jogBend.load (std::memory_order_relaxed) != 0.0)
            {
                phaseOffset = error;        // Handkorrektur des DJs respektieren
            }
            else
            {
                correction = juce::jlimit (-0.02, 0.02, wrap (error - phaseOffset) * 0.5);
            }
            alignPending = false;
        }
    }
    else if (running)
    {
        alignPending = false;
    }

    const double bend = (bendUp.isOn() ? 0.04 : 0.0) - (bendDown.isOn() ? 0.04 : 0.0) + jogBend.load (std::memory_order_relaxed);
    rateTarget = tempo * (1.0 + bend) * (1.0 + correction);
}

bool DeckEngine::readFrame (double pos, float& l, float& r) const noexcept
{
    constexpr int taps = dsp::SincTables::taps;
    const auto base = (std::int64_t) std::floor (pos);
    const auto first = base - (taps / 2 - 1);
    const auto ready = track->framesReady();

    if (base >= ready)
        return false;

    const double phase = (pos - (double) base) * dsp::SincTables::phases;
    const int p = (int) phase;
    const float frac = (float) (phase - p);
    const auto& a = (*table)[(size_t) p];
    const auto& b = (*table)[(size_t) juce::jmin (p + 1, dsp::SincTables::phases)];

    const float* sl; const float* sr;
    float tmpL[taps], tmpR[taps];
    const bool contiguous = first >= 0 && first + taps <= ready
                         && (first >> Track::chunkBits) == ((first + taps - 1) >> Track::chunkBits);
    if (contiguous)
    {
        sl = track->read (0, first);
        sr = track->read (1, first);
    }
    else
    {
        for (int i = 0; i < taps; ++i)
        {
            const auto f = first + i;
            const bool valid = f >= 0 && f < ready;
            tmpL[i] = valid ? *track->read (0, f) : 0.0f;
            tmpR[i] = valid ? *track->read (1, f) : 0.0f;
        }
        sl = tmpL; sr = tmpR;
    }

    float outL = 0.0f, outR = 0.0f;
    for (int i = 0; i < taps; ++i)
    {
        const float c = a[(size_t) i] + frac * (b[(size_t) i] - a[(size_t) i]);
        outL += sl[i] * c;
        outR += sr[i] * c;
    }
    l = outL; r = outR;
    return true;
}

void DeckEngine::render (float* left, float* right, int n) noexcept
{
    std::fill_n (left, n, 0.0f);
    std::fill_n (right, n, 0.0f);
    if (track == nullptr)
        return;

    const double target = scratchTarget.load();
    const double speed = scratching ? juce::jmin (12.0, std::abs (target - main.pos) / (0.015 * track->sampleRate)) : juce::jmax (rate, rateTarget);
    table = &tables.forRatio (juce::jmax (0.01, speed * ratio));
    const double startPos = main.pos;

    for (int i = 0; i < n; ++i)
    {
        float l = 0.0f, r = 0.0f;
        rate += (rateTarget - rate) * rateSmoothing;
        if (std::abs (rateTarget - rate) < 1.0e-9)
            rate = rateTarget;

        if (running || scratching)
        {
            double step = rate * ratio;
            float level = 1.0f;
            if (scratching)
            {
                scratchSmooth += (target - scratchSmooth) * scratchCoef;
                step = (scratchSmooth - main.pos) * scratchCoef;
                level = juce::jmin (1.0f, (float) std::abs (step / ratio) * 25.0f);     // stehende Platte ist still
            }

            if (readFrame (main.pos, l, r))
            {
                main.gain = juce::jmin (1.0f, main.gain + mainFade);
                left[i] += l * main.gain * level;
                right[i] += r * main.gain * level;
                const double previous = main.pos;
                main.pos += step;
                main.step = step;

                if (loopActive && ! scratching && previous < loopEnd && main.pos >= loopEnd)
                {
                    tail = main;
                    main.pos -= loopEnd - loopStart;
                    main.gain = 0.0f;
                    mainFade = crossFade;
                }
            }
            else if (scratching)
            {
                main.pos += step;
            }
            else if (track->isComplete())
            {
                main.pos = (double) track->totalFrames();
                running = slipping = false;
                previewKey = nullptr;
                play.set (0.0);
            }
            // sonst: Dekodierung holt noch auf, Position wartet

            if (slipping)
                slipPos += rate * ratio;
        }

        if (tail.gain > 0.0f)
        {
            if (readFrame (tail.pos, l, r))
            {
                left[i] += l * tail.gain;
                right[i] += r * tail.gain;
            }
            tail.pos += tail.step;
            tail.gain -= crossFade;
        }
    }

    applyKeyLock (left, right, n, startPos);
}

void DeckEngine::applyKeyLock (float* left, float* right, int n, double startPos) noexcept
{
    auto& k = *stretcher;
    const bool wanted = keylock.isOn() && running && ! scratching && std::abs (rateTarget - 1.0) > 0.0005;
    if (! wanted && k.mix <= 0.0f)
    {
        k.valid = 0;
        return;
    }

    /*  Die Korrektur braucht Vorlauf. Sie wird daher mit Audio gefüttert, das dem Deck um ihre Latenz voraus ist.
        Nach Sprüngen passt der Vorlauf nicht mehr: Dann läuft kurz das direkte Signal, bis er wieder gefüllt ist.  */
    double step = rate * ratio;
    double expected = startPos + k.latency * step;
    const double loopLength = loopEnd - loopStart;
    const bool looping = loopActive && startPos < loopEnd && loopLength > 0.0;
    if (looping && expected >= loopEnd)
        expected = loopStart + std::fmod (expected - loopStart, loopLength);

    double drift = expected - k.feed;
    if (looping)
        drift -= std::round (drift / loopLength) * loopLength;
    if (std::abs (drift) > 0.02 * track->sampleRate)
    {
        k.feed = expected;
        k.valid = 0;
        drift = 0.0;
    }
    const double nudge = juce::jlimit (-0.1, 0.1, drift * 0.02 / n);

    constexpr int maxBlock = 128;
    float in[2][maxBlock], out[2][maxBlock];
    jassert (n <= maxBlock);
    for (int i = 0; i < n; ++i)
    {
        in[0][i] = in[1][i] = 0.0f;
        if (k.feed >= 0.0)
            readFrame (k.feed, in[0][i], in[1][i]);
        const double previous = k.feed;
        k.feed += step + nudge;
        if (looping && previous < loopEnd && k.feed >= loopEnd)
            k.feed -= loopLength;
    }
    float* const ins[] { in[0], in[1] };
    float* const outs[] { out[0], out[1] };
    const bool usable = wanted && k.valid >= k.latency + n;
    k.process (ins, outs, n, rate);

    for (int i = 0; i < n; ++i)
    {
        k.mix = juce::jlimit (0.0f, 1.0f, k.mix + (usable ? k.mixStep : -k.mixStep));
        left[i] += k.mix * (out[0][i] - left[i]);
        right[i] += k.mix * (out[1][i] - right[i]);
    }
}

void DeckEngine::publishPosition() noexcept
{
    const double values[numPublished] { main.pos, cuePoint, running && ! scratching && track != nullptr ? track->sampleRate * rate : 0.0,
                                        juce::Time::getMillisecondCounterHiRes(), tempo, loopStart, loopEnd, loopActive ? 1.0 : 0.0, track != nullptr ? track->sampleRate : 0.0 };
    // Seqlock: Leser verwerfen Werte, die während des Schreibens gelesen wurden.
    sequence.fetch_add (1);
    for (size_t i = 0; i < numPublished; ++i)
        published[i].store (values[i]);
    sequence.fetch_add (1);
}

DeckEngine::Position DeckEngine::getPosition() const noexcept
{
    double v[numPublished] {};
    for (int attempt = 0; attempt < 100; ++attempt)
    {
        const auto before = sequence.load();
        for (size_t i = 0; i < numPublished; ++i)
            v[i] = published[i].load();
        if ((before & 1) == 0 && sequence.load() == before)
            break;
    }
    return { v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8] };
}
}
