#pragma once
#include "DmxOutput.h"
#include "Layout.h"
#include "core/ControlCatalog.h"
#include <juce_events/juce_events.h>
#include <juce_graphics/juce_graphics.h>

namespace dj
{
/**
    Besitzt Patch, Lampenbibliothek, Auswahl, Gruppen, Presets, Executoren und Ausgabe des Lichts. Nur Message-Thread.
    Patch, Show und Verbindung stehen in licht.json, Lampentypen im Ordner "lampen" daneben.
*/
class LightManager : public juce::ChangeBroadcaster, private juce::Timer
{
public:
    LightManager (ControlRegistry&, const juce::File& dataDir);
    ~LightManager() override;
    std::function<void (const juce::String&)> onMessage;
    const juce::String& getLoadWarning() const { return loadWarning; }

    // Patch
    const std::vector<light::Fixture>& getFixtures() const { return fixtures; }
    const light::Fixture* find (int id) const;
    /** Legt count Lampen hintereinander an. universe oder address 0 = nächster freier Platz. */
    juce::Result add (const juce::String& typeKey, const juce::String& modeName, const juce::String& name, int count, int universe, int address);
    /** Ändert die ausgewählten Lampen; mehrere erhalten fortlaufende Adressen und Nummern. */
    juce::Result changeSelected (const juce::String& typeKey, const juce::String& modeName, const juce::String& name, int universe, int address);
    void removeSelected();
    void setInverted (bool pan, bool on);
    /** Leer oder eine Warnung: Typ fehlt oder Adressen überschneiden sich. */
    juce::String getProblem (const light::Fixture&) const;

    // Auswahl und Werte
    void select (std::vector<int> ids);
    const std::vector<int>& getSelection() const { return selection; }
    bool isSelected (int id) const { return std::find (selection.begin(), selection.end(), id) != selection.end(); }
    const light::Fixture* first() const { return selection.empty() ? nullptr : find (selection.front()); }
    bool selectionSupports (int parameter) const;
    /** Setzt einen einzelnen Kanal der ausgewählten Lampen gleicher Bauart wie die erste. */
    void setChannel (int channel, juce::uint32 value);

    // Show, Umsetzung in LightShow.cpp. Plätze zählen ab 0.
    const light::Group& getGroup (int i) const       { return groups[(size_t) i]; }
    const light::Preset& getPreset (int i) const     { return presets[(size_t) i]; }
    const light::Executor& getExecutor (int i) const { return executors[(size_t) i]; }
    const light::Phaser& getPhaser (int i) const     { return phasers[(size_t) i]; }
    light::Tempo& getTempo()                         { return tempo; }
    light::Moment moment() const { const double now = clock(); return { now, tempo.at (now) }; }
    /** Lampen mit Handwerten. Diese gehen vor alle Cues. */
    int countTouched() const;
    /** Fehlt overwrite, bleibt ein belegter Platz unverändert und die Antwort ist ein Fehler. */
    juce::Result storeGroup (int, bool overwrite);
    juce::Result storePreset (int, light::Category, bool overwrite);
    juce::Result addCue (int executor);
    /** Handwerte in einen Cue: ersetzen oder nur ergänzen. */
    juce::Result updateCue (int executor, int cue, bool replace);
    juce::Result editCue (int executor, int cue, const juce::String& name, double fade, double follow);
    void moveCue (int executor, int cue, int by);
    void removeCue (int executor, int cue);
    /** Holt den Stand eines Cues samt der Werte aus den Cues davor als Handwerte. */
    void loadCue (int executor, int cue);
    void editExecutor (int, const juce::String& name, double offFade, bool loop);
    void renameGroup (int, const juce::String&);
    void renamePreset (int, const juce::String&);
    void clearGroup (int);
    void clearPreset (int);                     // Cues behalten die Werte
    void clearExecutor (int);
    void selectGroup (int, bool add);
    void applyPreset (int);
    /** Legt den Phaser in der Reihenfolge der Auswahl auf die gewählten Lampen; läuft er dort schon, nimmt er ihn weg. */
    void applyPhaser (int);
    bool isPhaserOn (int) const;                // bei allen gewählten Lampen, die ihn können
    /** Wirkt sofort überall, wo der Phaser benutzt wird. final: auch speichern (nicht bei jedem Schritt eines Reglers). */
    void setPhaser (int, light::Phaser, bool final);
    /** Handwerte der ersten gewählten Lampe als weiteren Schritt anhängen. */
    juce::Result addPhaserStep (int);
    juce::Result takeStep (light::PhaserStep&, bool relative) const;
    void clearPhaser (int);                     // Cues und Presets behalten den Grundwert als Standbild
    int freePhaser() const;                     // erster leerer Platz oder -1
    void goTo (int executor, int cue);
    void go (int executor);
    void back (int executor);
    void off (int executor);
    bool isRunning (int executor) const { return executors[(size_t) executor].current >= 0; }
    /** Farbe für die Anzeige, falls das Preset eine enthält. */
    std::optional<juce::Colour> getColour (const light::Preset&) const;
    /** Fragt vor dem Überschreiben nach. Setzt das Lichtfenster; ohne Fenster wird nichts überschrieben. */
    std::function<void (const juce::String& what, std::function<void()>)> confirm;
    std::function<void (const juce::String&)> onHint;           // Meldung im Lichtfenster, sonst onMessage
    /** Blendet weiter und schaltet fällige Cues; läuft sonst über den Timer. */
    void advance();
    std::function<double()> clock;                              // Millisekunden; nur Tests ersetzen sie

    // Layouts und Macros, Umsetzung in LightLayouts.cpp
    const light::Layout& getLayout (int i) const     { return layouts[(size_t) i]; }
    int getShownLayout() const                       { return shownLayout; }
    void showLayout (int);
    void setLayout (int, light::Layout);
    /** Legt die Lampen auf freie Plätze; schon vorhandene bleiben, wo sie sind. */
    juce::Result addLamps (int layout, const std::vector<int>& ids);
    /** Kopiert ein Bild verkleinert in den Datenordner. name: Dateiname für LayoutItem::image. */
    juce::Result importImage (const juce::File&, juce::String& name);
    juce::File getImageFile (const juce::String& name) const;       // leer = der Ordner
    const light::Macro& getMacro (int i) const       { return macros[(size_t) i]; }
    void setMacro (int, light::Macro);                              // ohne Schritte = löschen
    void runMacro (int);                                            // läuft es schon, bricht es ab
    bool isMacroRunning (int i) const                { return running[(size_t) i].next < running[(size_t) i].steps.size(); }

    // Lampenbibliothek
    const std::vector<std::shared_ptr<const light::FixtureType>>& getTypes() const { return types; }
    std::shared_ptr<const light::FixtureType> findType (const juce::String& key) const;
    /** GDTF oder grandMA2 (.xml, .xmlp). Kopiert die Datei in den Datenordner. */
    juce::Result importFixture (const juce::File&, juce::String& key);
    /** Speichert einen eigenen Typ; leerer key legt ihn neu an. */
    juce::Result saveCustom (juce::String& key, const juce::String& manufacturer, const juce::String& name, const juce::String& modeName, std::vector<light::Slot>);
    juce::Result removeType (const juce::String& key);
    int countUsing (const juce::String& typeKey) const;

    // Verbindung
    const light::OutputConfig& getConfig() const { return config; }
    juce::Result setConfig (light::OutputConfig);
    light::DmxOutput::Status getStatus() const { return output.getStatus(); }
    void searchNodes();
    bool isSearching() const { return search != nullptr && search->isThreadRunning(); }
    std::vector<light::ArtNode> getNodes (juce::String& error) const;

private:
    struct NodeSearch : juce::Thread
    {
        explicit NodeSearch (LightManager& m) : Thread ("Art-Net-Suche"), owner (m) {}
        ~NodeSearch() override { stopThread (2000); }
        void run() override;
        LightManager& owner;
        std::mutex lock;
        std::vector<light::ArtNode> nodes;
        juce::String error;
    };

    void load();
    void save();
    void loadTypes();
    void bindModes();                           // Verweise auf die Modi nach Änderungen der Bibliothek erneuern
    juce::Result place (std::vector<light::Fixture*>, int universe, int address);
    bool isFree (int universe, int address, int footprint, const std::vector<int>& ignored) const;
    void apply (int parameter, double value);
    void reflect (bool force = true);                           // Regler zeigen die erste ausgewählte Lampe
    void step (int by);
    void publish (bool patchChanged);
    void timerCallback() override { advance(); }
    void connectShow();
    void connectLayouts();
    void advanceMacros();
    bool anyMacroRunning() const;
    void say (const juce::String&);
    void pressed (const juce::String& what, std::function<juce::Result (bool overwrite)> store, std::function<void()> recall, bool occupied);
    void start (int executor, int cue, double seconds, double at);
    void stop (int executor, double seconds);
    void rebuildLayers();                       // nach Änderungen an Patch, Cues oder Presets
    light::Look tracked (const light::Executor&, int cue) const;
    light::Look touchedLook (light::Category, bool selectedOnly) const;
    void forEachLook (const std::function<void (light::Look&)>&);
    void forgetPhaser (int slot);
    void rebindPhasers();
    void showChanged (bool looks = true);       // looks: laufende Executoren neu aufbauen
    void forgetRemovedFixtures();
    void loadShow (const juce::var&);
    void saveShow (juce::DynamicObject&) const;

    ControlRegistry& registry;
    const juce::File file, typeFolder;
    std::vector<std::shared_ptr<const light::FixtureType>> types;
    std::vector<light::Fixture> fixtures;
    std::vector<int> selection;
    std::array<light::Group, numLightGroups> groups;
    std::array<light::Preset, numLightPresets> presets;
    std::array<light::Executor, numLightExecutors> executors;
    light::PhaserPool phasers;
    std::array<light::Layout, numLightLayouts> layouts;
    std::array<light::Macro, numLightMacros> macros;
    struct RunningMacro { std::vector<light::MacroStep> steps; size_t next = 0; double at = 0.0; };
    std::array<RunningMacro, numLightMacros> running;
    int shownLayout = 0;
    bool recalling = false;                     // Macro-Schritte rufen immer ab, auch wenn SPEICHERN leuchtet
    light::Tempo tempo;
    light::Layers layers;                       // zuletzt gestarteter Executor hinten
    std::array<bool, numLightExecutors> flashStarted {};
    double nextRefresh = 0.0;
    bool wasMoving = false;                     // nach der Überblendung noch einmal den Endstand zeigen
    light::OutputConfig config;
    juce::String loadWarning;
    int nextId = 1;
    std::array<double, lightParameters.size()> shown {};       // zuletzt von reflect() gesetzte Werte
    std::vector<ControlRegistry::Subscription> subscriptions;
    std::unique_ptr<NodeSearch> search;
    light::DmxOutput output;                    // zuletzt: hört zuerst auf
};
}
