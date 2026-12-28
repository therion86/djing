#pragma once
#include "NowPlaying.h"
#include "VideoEngine.h"
#include <map>
#include <optional>
#include <set>

namespace dj
{
struct LibraryTrack;
/**
    Verbindet Oberfläche, Bibliothek und Video-Engine: Clip-Matrix, Songvideos, Ausgabe und Einstellungen.
    Alle Methoden auf dem Message-Thread; Dateisuche und Vorschaubilder laufen im Hintergrund.
*/
class VideoManager : public juce::ChangeBroadcaster, private juce::Timer
{
public:
    VideoManager (ControlRegistry&, AudioEngine&, TrackLoader&, MusicLibrary&, SettingsManager&, NowPlaying&);
    ~VideoManager() override;

    // --- Clip-Matrix ---
    const VideoClip& getClip (int layer, int column) const { return clips[(size_t) layer][(size_t) column]; }
    void setClip (int layer, int column, const VideoClip&);
    void setClips (int layer, int column, const juce::Array<juce::File>&);      // füllt ab hier freie Zellen der Reihe
    void swapClips (int layerA, int columnA, int layerB, int columnB);

    // --- Songvideos ---
    enum class Origin { none, assigned, automatic, override_ };
    struct DeckState { std::vector<SongVideo> videos; Origin origin = Origin::none; bool searching = false; };
    const DeckState& getDeckState (int deck) const { return decks[(size_t) deck].state; }
    /** Anderes Video für den geladenen Track, bis ein neuer geladen wird. Leere Datei = zurück zur Zuordnung. */
    void setOverride (int deck, const juce::File&);
    /** Zeigt eines der Videos dieses Decks, solange kein automatischer Wechsel eingestellt ist. */
    void showVideo (int deck, int index);
    /** Ordnet das auf das Deck gezogene Video dem Song dauerhaft zu, vor allen anderen. */
    void keepOverride (int deck);
    /** Video auf ein Deck gelegt: gehört ab jetzt fest zu diesem Song. Bilder und Songs außerhalb der Bibliothek nur bis zum nächsten Track. */
    void assignToDeck (int deck, const juce::File&);
    /** Nimmt ein fest zugeordnetes Video wieder vom Song. War es das letzte, sucht Djing wieder selbst. */
    void removeFromSong (int deck, const juce::File&);
    void nextVideo();                                                           // für das gerade gezeigte Deck
    /** Hängt Videos an einen Track der Bibliothek an. */
    void addSongVideos (std::int64_t track, const juce::Array<juce::File>&);
    /** Ergänzt ein noch nicht eingestelltes Video um Tempo, Einsatz und Schnitte aus dem Vergleich der Tonspuren.
        Ist noch nichts bekannt, beginnt der Vergleich im Hintergrund; danach folgt eine ChangeMessage. */
    SongVideo fitted (std::int64_t track, const juce::File& song, const SongVideo&);
    bool isFitting (const juce::File& song, const juce::File& video) const { return fitting.contains (fitKey (song, video)); }
    void fitAgain (std::int64_t track, const juce::File& song, const juce::File& video);
    /** Lautstärkeverlauf beider Tonspuren zum Zeichnen, 100 Werte je Sekunde. done läuft auf dem Message-Thread. */
    using Peaks = std::vector<std::uint8_t>;
    void readPeaks (const juce::File& song, const juce::File& video, std::function<void (Peaks song, Peaks video)> done);
    /** Sucht ein passendes Video: gleicher Name im selben Ordner, der Song selbst, dann der Videoordner. */
    static juce::File findVideoFor (const juce::File& song, const juce::String& artist, const juce::String& title, const std::map<juce::String, juce::File>& index);
    /** Dieselbe Suche für einen Hintergrundauftrag, mit dem jetzigen Stand des Videoordners. */
    std::function<juce::File (const LibraryTrack&)> getFinder() const;
    static std::map<juce::String, juce::File> indexFolder (const juce::File&, const std::atomic<bool>& stop);
    static juce::String normalised (const juce::String& name);

    // --- Einstellungen ---
    juce::File getFallback() const { return scene.fallback; }
    void setFallback (const juce::File&);
    juce::File getPreview() const { return scene.preview; }
    void setPreview (const juce::File&);
    juce::File getVideoFolder() const { return folder; }
    void setVideoFolder (const juce::File&);
    void rescanFolder();
    int getFolderCount() const { return index != nullptr ? (int) index->size() : 0; }
    bool isScanning() const { return scanning; }
    juce::Point<int> getSize() const { return { scene.width, scene.height }; }
    void setSize (int width, int height);

    // --- Projektionsmapping ---
    const Mapping& getMapping() const { return mapping_; }
    void setMapping (const Mapping&);
    /** Monitor des Ausgangs; ohne Auswahl der erste freie Nebenbildschirm. Leer = keiner. */
    juce::String getMonitor (int output = 0) const;
    /** Belegt schon ein anderer Ausgang den Monitor, tauschen die beiden. */
    void setMonitor (const juce::String&, int output = 0);
    juce::Point<int> getOutputSize (int output) const;
    bool usesMonitor (const juce::String&) const;
    juce::StringArray getPresetNames() const;
    juce::String getPreset() const { return preset; }                           // zuletzt geladen oder gespeichert
    bool isPresetModified() const;
    void savePreset (const juce::String& name);                                 // gleicher Name wird ersetzt
    void loadPreset (const juce::String& name);
    void deletePreset (const juce::String& name);
    double getShift() const { return scene.shiftMs; }
    void setShift (double ms);

    /** Vorschaubild oder leer; fehlende werden erzeugt und per ChangeMessage gemeldet. */
    juce::Image getThumbnail (const juce::File&);
    /** true, wenn sich aus der Datei kein Bild lesen ließ. */
    bool isBroken (const juce::File& f) const { return broken.contains (f.getFullPathName()); }

    VideoEngine& getEngine() { return engine; }
    std::function<double()> getAudioLatencyMs;
    std::function<void (const juce::String&)> onMessage;

private:
    void timerCallback() override;
    void publish();
    void resolve (int deck);
    void findMatches();
    static juce::String fitKey (const juce::File& song, const juce::File& video) { return song.getFullPathName() + "|" + video.getFullPathName(); }
    void startFit (std::int64_t track, const juce::File& song, const juce::File& video);
    void saveClips();
    void report (const juce::String& m) { if (onMessage) onMessage (m); }
    void outputSwitched (bool on);
    void stepPreset (int by);
    void savePresets();

    struct Deck { std::shared_ptr<Track> track; DeckState state; juce::File override_; std::uint32_t libraryRevision = 0; int job = 0; };

    ControlRegistry& registry;
    TrackLoader& loader;
    MusicLibrary& library;
    SettingsManager& settings;
    NowPlaying& nowPlaying;
    std::array<std::array<VideoClip, (size_t) numClipColumns>, (size_t) numVideoLayers> clips;
    std::array<Deck, (size_t) numDecks> decks;
    VideoScene scene;
    Mapping mapping_;
    std::vector<std::pair<juce::String, Mapping>> presets;
    juce::String preset;
    std::uint32_t nextRevision = 1;
    juce::File folder;
    std::shared_ptr<const std::map<juce::String, juce::File>> index;
    bool scanning = false;
    int scanJob = 0, matchedTracks = 0;
    bool matching = false, matchAgain = true;
    std::shared_ptr<std::map<juce::String, bool>> ownPicture = std::make_shared<std::map<juce::String, bool>>();    // nur im Suchauftrag benutzt
    std::map<juce::String, juce::Image> thumbnails;
    std::set<juce::String> requested, broken, fitting;
    std::map<juce::String, SongVideo> fits;
    std::vector<ControlRegistry::Subscription> subscriptions;
    std::shared_ptr<std::atomic<bool>> stop = std::make_shared<std::atomic<bool>> (false);
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    VideoEngine engine;
    juce::ThreadPool pool { juce::ThreadPoolOptions{}.withNumberOfThreads (2).withThreadName ("Djing Videodateien").withDesiredThreadPriority (juce::Thread::Priority::low) };
    juce::ThreadPool fitPool { juce::ThreadPoolOptions{}.withNumberOfThreads (1).withThreadName ("Djing Videoabgleich").withDesiredThreadPriority (juce::Thread::Priority::low) };
};
}
