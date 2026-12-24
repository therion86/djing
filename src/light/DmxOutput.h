#pragma once
#include "Playback.h"
#include "core/ControlRegistry.h"
#include <map>
#include <mutex>

namespace dj::light
{
struct NetAdapter
{
    juce::String name;                          // Anzeigename von Windows, z. B. "Ethernet"
    juce::String address, broadcast;            // IPv4
    static std::vector<NetAdapter> all();
};

struct OutputConfig
{
    bool sacn = false;
    juce::String adapter;                       // leer = Windows entscheidet
    juce::String target;                        // leer = Art-Net per Broadcast, sACN per Multicast
    int firstArtnet = 0, firstSacn = 1;         // Nummer im Netz für Djing-Universum 1
    juce::String cid;                           // feste Kennung dieses Senders (sACN)
    int port = 0;                               // 0 = Standard; nur Tests ändern ihn
    bool operator== (const OutputConfig&) const = default;
    int number (int universe) const { return universe - 1 + (sacn ? firstSacn : firstArtnet); }
};

constexpr int artnetPort = 6454, sacnPort = 5568, maxUniverses = 32;

// Pakete nach Art-Net 4 und ANSI E1.31
std::vector<juce::uint8> artDmxPacket (int portAddress, juce::uint8 sequence, const Universe&);
std::vector<juce::uint8> artPollPacket();
std::vector<juce::uint8> sacnPacket (int universe, juce::uint8 sequence, const juce::Uuid& cid, const Universe&, bool terminated);

struct ArtNode { juce::String address, shortName, longName; std::vector<int> outputs; };
/** Prüft Länge und Inhalt; Antworten kommen ungeprüft aus dem Netz. */
std::optional<ArtNode> parseArtPollReply (const void* data, size_t size);
/** Fragt alle Adapter ab und sammelt die Antworten. Blockiert bis zu milliseconds, nicht auf dem UI-Thread verwenden. */
std::vector<ArtNode> findArtNodes (int milliseconds, const std::function<bool()>& cancelled, juce::String& error);

struct LightScene
{
    std::vector<Fixture> fixtures;
    Layers layers;                              // laufende Executoren, zuletzt gestarteter hinten
    bool animated = false;                      // Handwerte mit Phaser: jedes Bild neu rechnen
    const Tempo* tempo = nullptr;               // überlebt die Szene
    OutputConfig config;
};

/**
    Rechnet und sendet auf eigenem Thread mit bis zu 40 Bildern/s. Master, Blackout, Ausgabe und Strobosperre liest er
    direkt aus der Registry, sie wirken also auch bei blockierter Oberfläche. Der Audio-Thread kennt ihn nicht.
    Unveränderte Universen wiederholt er nach drei Paketen nur noch alle 800 ms.
*/
class DmxOutput : private juce::Thread
{
public:
    explicit DmxOutput (ControlRegistry&);
    ~DmxOutput() override;                      // dunkelt vorher ab, falls die Ausgabe läuft

    void setScene (std::shared_ptr<const LightScene>);

    struct Status { bool sending = false; int universes = 0, packetsPerSecond = 0; juce::String error; };
    Status getStatus() const;

private:
    class Socket;
    struct Sent { Universe data {}; juce::uint8 sequence = 0; int repeats = 0; double lastMs = 0.0; bool valid = false; };

    void run() override;
    std::map<int, Universe> compute (const LightScene&, bool dark) const;
    void send (Socket&, const OutputConfig&, int universe, const Universe&, bool terminated = false);
    void farewell (Socket&);

    Control &enabled, &master, &blackout, &strobe;
    mutable std::mutex lock;
    std::shared_ptr<const LightScene> scene;    // geschützt durch lock
    Status status;                              // geschützt durch lock

    // Nur Sende-Thread
    std::shared_ptr<const LightScene> lastScene;
    OutputConfig active;
    juce::Uuid cid;
    std::map<int, Sent> sent;
    int packets = 0;
    juce::String sendError;
};
}
