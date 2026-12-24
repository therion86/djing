#pragma once
#include "DmxOutput.h"
#include "core/ControlCatalog.h"
#include <juce_events/juce_events.h>

namespace dj
{
/**
    Besitzt Patch, Lampenbibliothek, Auswahl und Ausgabe des Lichts. Nur Message-Thread.
    Patch und Verbindung stehen in licht.json, Lampentypen im Ordner "lampen" daneben.
*/
class LightManager : public juce::ChangeBroadcaster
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
    void reflect();                             // Regler zeigen die erste ausgewählte Lampe
    void step (int by);
    void publish (bool patchChanged);

    ControlRegistry& registry;
    const juce::File file, typeFolder;
    std::vector<std::shared_ptr<const light::FixtureType>> types;
    std::vector<light::Fixture> fixtures;
    std::vector<int> selection;
    light::OutputConfig config;
    juce::String loadWarning;
    int nextId = 1;
    std::array<double, lightParameters.size()> shown {};       // zuletzt von reflect() gesetzte Werte
    std::vector<ControlRegistry::Subscription> subscriptions;
    std::unique_ptr<NodeSearch> search;
    light::DmxOutput output;                    // zuletzt: hört zuerst auf
};
}
