#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <atomic>
#include <memory>
#include <vector>

namespace dj
{
/** Wellenform-Daten: Spitzenpegel gesamt und je Frequenzband, 0..255. */
struct WaveBin { std::uint8_t peak = 0, low = 0, mid = 0, high = 0; };

/**
    Veränderliche Angaben zu einem Track, Zeiten in Sekunden. Einzelwerte sind atomar:
    Der Audio-Thread setzt Cues, UI und Analyse setzen Grid und Tonart. Jede Änderung, die
    gespeichert werden soll, erhöht revision.
*/
struct TrackMeta
{
    TrackMeta() { for (auto& h : hotCues) h.store (-1.0); }
    std::atomic<double> bpm { 0.0 }, firstBeat { 0.0 }, cue { 0.0 };
    std::array<std::atomic<double>, 8> hotCues;
    std::atomic<int> key { -1 };            // 0..11 Dur ab C, 12..23 Moll ab C
    std::atomic<std::uint32_t> revision { 0 };

    void changed() noexcept { revision.fetch_add (1, std::memory_order_release); }
};

/**
    Vollständig dekodierter Track (Stereo, float) in fest großen Blöcken.

    Ein Lade-Thread schreibt, beliebig viele Threads lesen alles unterhalb von framesReady().
    Blöcke werden nie verschoben, daher braucht der Audio-Thread keine Sperre und die
    Gesamtlänge muss beim Start des Dekodierens nicht bekannt sein.
*/
class Track
{
public:
    static constexpr int chunkBits = 17, chunkFrames = 1 << chunkBits, maxChunks = 8192, binsPerSecond = 150;
    static constexpr int binsPerChunk = 4096, maxBinChunks = 1024;

    Track (juce::File f, double rate, std::int64_t estimatedFrames)
        : file (std::move (f)), title (file.getFileNameWithoutExtension()), sampleRate (rate), total (estimatedFrames),
          chunks ((size_t) maxChunks), binChunks ((size_t) maxBinChunks) {}

    const juce::File file;
    juce::String title, artist;         // nach der Übergabe nur noch auf dem Message-Thread
    const double sampleRate;
    mutable TrackMeta meta;
    std::int64_t libraryId = 0;         // 0 = nicht in der Bibliothek; vor der Übergabe gesetzt

    std::int64_t framesReady() const noexcept { return ready.load (std::memory_order_acquire); }
    std::int64_t totalFrames() const noexcept { return juce::jmax (total.load (std::memory_order_acquire), framesReady()); }
    bool isComplete() const noexcept          { return complete.load (std::memory_order_acquire); }
    double lengthSeconds() const noexcept     { return (double) totalFrames() / sampleRate; }

    /** Zeiger auf Frame i eines Kanals; gültig bis zum Ende des Blocks. Nur für 0 <= i < framesReady(). */
    const float* read (int channel, std::int64_t i) const noexcept
    {
        return chunks[(size_t) (i >> chunkBits)].get() + channel * chunkFrames + (i & (chunkFrames - 1));
    }

    int binsReady() const noexcept { return numBins.load (std::memory_order_acquire); }
    WaveBin bin (int i) const noexcept { return binChunks[(size_t) (i / binsPerChunk)][i % binsPerChunk]; }

    // --- nur für den Lade-Thread ---
    /** Hängt Audio an. false = Track zu lang. */
    bool append (const float* left, const float* right, int n)
    {
        auto pos = ready.load (std::memory_order_relaxed);
        while (n > 0)
        {
            const auto c = (size_t) (pos >> chunkBits);
            if (c >= chunks.size())
                return false;
            if (chunks[c] == nullptr)
                chunks[c] = std::make_unique_for_overwrite<float[]> ((size_t) chunkFrames * 2);

            const int offset = (int) (pos & (chunkFrames - 1)), m = juce::jmin (n, chunkFrames - offset);
            std::copy_n (left, m, chunks[c].get() + offset);
            std::copy_n (right, m, chunks[c].get() + chunkFrames + offset);
            left += m; right += m; n -= m; pos += m;
            ready.store (pos, std::memory_order_release);
        }
        return true;
    }

    void appendBin (WaveBin b)
    {
        const int i = numBins.load (std::memory_order_relaxed);
        const auto c = (size_t) (i / binsPerChunk);
        if (c >= binChunks.size())
            return;
        if (binChunks[c] == nullptr)
            binChunks[c] = std::make_unique<WaveBin[]> ((size_t) binsPerChunk);
        binChunks[c][i % binsPerChunk] = b;
        numBins.store (i + 1, std::memory_order_release);
    }

    void finish()
    {
        total.store (framesReady(), std::memory_order_release);
        complete.store (true, std::memory_order_release);
    }

private:
    std::atomic<std::int64_t> total, ready { 0 };
    std::atomic<int> numBins { 0 };
    std::atomic<bool> complete { false };
    std::vector<std::unique_ptr<float[]>> chunks;
    std::vector<std::unique_ptr<WaveBin[]>> binChunks;
};
}
