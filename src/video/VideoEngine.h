#pragma once
#include "MappingRenderer.h"
#include "OutputWindow.h"
#include "VideoCompositor.h"
#include "VideoSync.h"
#include "audio/AudioEngine.h"
#include "core/ControlCatalog.h"

namespace dj
{
/** Zelle der Clip-Matrix. */
struct VideoClip
{
    juce::File file;
    double in = 0.0, out = 0.0;     // Sekunden; out <= in = bis zum Ende
    bool loop = true;
    int beats = 0;                  // > 0: Durchlauf dauert so viele Beats, sonst eigenes Tempo
    double speed = 1.0;
    bool isEmpty() const { return file == juce::File(); }
    bool operator== (const VideoClip&) const = default;
};

/** Alles, was die Oberfläche der Engine vorgibt. Nach der Übergabe unverändert. */
struct VideoScene
{
    struct Deck
    {
        std::shared_ptr<Track> track;
        std::vector<SongVideo> videos;
        std::uint32_t revision = 0;     // neue Nummer = Videos neu öffnen
        int skip = 0;                   // von Hand weitergeschaltet
    };
    std::array<Deck, (size_t) numDecks> decks;
    std::array<std::array<VideoClip, (size_t) numClipColumns>, (size_t) numVideoLayers> clips;
    juce::File fallback, preview;       // Hintergrund für Songs ohne Video; von Hand gewählte Vorschau
    struct Output { MappingScreen screen; int width = 1920, height = 1080; };       // Monitor aufgelöst, Größe auch ohne offenes Fenster
    std::vector<Output> outputs;
    int width = 1920, height = 1080;    // Größe des gemischten Bilds
    double shiftMs = 0.0;               // positiv = Bild früher
    OutputLook titleLook;
    OutputText titleText;
    int titleRevision = 0;
};

/**
    Rechnet das Videobild auf einem eigenen Thread mit eigenem Grafikgerät. Liest Decks und Controls nur mit;
    der Audio-Thread weiß nichts von ihr. Ohne sichtbare Ausgabe schläft sie und belegt keine Grafikkarte.
*/
class VideoEngine : private juce::Thread
{
public:
    static constexpr int previewWidth = 384, previewHeight = 216;

    VideoEngine (ControlRegistry&, AudioEngine&);
    ~VideoEngine() override;

    // Message-Thread
    void setScene (std::shared_ptr<const VideoScene>);
    void trigger (int layer, int column);           // column -1 = Layer leeren
    void setPreviewVisible (bool);
    /** Zeigt in der Vorschau das Video dieses Decks, um es mit dem Song zu vergleichen; -1 = wie üblich. */
    void setCheckDeck (int deck);
    /** Bild dieses Ausgangs für den Mapping-Editor mitrechnen; -1 = keiner. */
    void setMappingView (int output);
    /** Für den Belastungstest: Grafikgerät aufgeben wie nach einem Neustart des Treibers. */
    void simulateDeviceLoss() { deviceLost = true; }

    std::atomic<int> shownDeck { -1 };              // laut Titelautomatik
    std::atomic<double> audioLatencyMs { 0.0 };

    struct Status
    {
        std::array<int, (size_t) numVideoLayers> active { -1, -1, -1 }, waiting { -1, -1, -1 };
        std::array<bool, (size_t) numDecks> deckReady {};   // liefert gerade ein Bild
        std::array<int, (size_t) numDecks> deckIndex { -1, -1, -1, -1 };
        std::array<double, (size_t) numDecks> deckTime {};  // Beginn des zuletzt gezeigten Videobilds
        int songDeck = -1, previewDeck = -1;
        bool output = false;
        double fps = 0.0, renderMs = 0.0;
        int lateFrames = 0;
        juce::Image live, preview, mapped;
        int mappedOutput = -1;
        struct Screen { bool open = false; int width = 0, height = 0, hertz = 0; };
        std::vector<Screen> screens;                        // je Ausgang der Szene
    };
    Status getStatus() const;

    std::function<void (const juce::String&)> onMessage;
    std::function<void()> onOutputClosed;

private:
    struct Session;
    void run() override;
    void post (std::function<void()>);
    void report (const juce::String&);

    ControlRegistry& registry;
    AudioEngine& audio;
    juce::CriticalSection lock;
    std::shared_ptr<const VideoScene> scene = std::make_shared<VideoScene>();
    std::vector<std::pair<int, int>> triggers;
    Status status;
    std::atomic<bool> previewVisible { false };
    std::atomic<int> mappingView { -1 }, checkDeck { -1 };
    std::atomic<bool> deviceLost { false };
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
};
}
