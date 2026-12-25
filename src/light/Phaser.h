#pragma once
#include "Fixture.h"
#include "core/ControlCatalog.h"
#include "core/ControlRegistry.h"
#include <functional>
#include <map>
#include <mutex>

/** Effekte aus Schritten, die im Takt umlaufen und über die gewählten Lampen verteilt sind. */
namespace dj::light
{
struct PhaserStep
{
    std::map<int, double> values;               // Bedienwert aus lightParameters → 0..1; bei relativer Position -1..1
    double width = 1.0;                         // Dauer im Verhältnis zu den anderen Schritten
    double transition = 1.0;                    // Anteil der Dauer für den Übergang vom vorigen Schritt; 0 = springt
    bool operator== (const PhaserStep&) const = default;
};

enum class Curve { linear, soft, round };       // round: Bogen durch alle Schritte, für Kreise
enum class Direction { forward, backward, bounce, random };
/** Was den Phaser bewegt: der Takt, oder die Lautstärke eines Bereichs. Dann ist leise der erste und laut der letzte Schritt. */
enum class Drive { beat, bass, mids, highs, total };

struct Phaser
{
    juce::String name;
    std::vector<PhaserStep> steps;
    Curve curve = Curve::soft;
    Direction direction = Direction::forward;
    Drive drive = Drive::beat;
    double beats = 4.0;                         // Dauer eines Umlaufs in Schlägen
    double spread = 1.0;                        // Verteilung über die Lampen, 1 = ein ganzer Umlauf
    int groups = 0;                             // jede n-te Lampe gleich; 0 = jede für sich
    int blocks = 1;                             // so viele Nachbarn gemeinsam
    int wings = 1;                              // gespiegelte Abschnitte
    bool solo = false;                          // Schritt 1 dauert genau einen Lampenplatz: eine nach der anderen
    bool relative = true;                       // Pan und Tilt um die aktuelle Position
    double size = 0.15;                         // Ausschlag der relativen Bewegung

    bool isEmpty() const { return steps.empty(); }
    std::vector<int> parameters() const;
    /** Grenzen einhalten und fehlende Werte aus dem vorigen Schritt ergänzen. */
    void tidy();
    bool operator== (const Phaser&) const = default;
};
/** Teilt den Schritt an der Stelle t (0..1 des Umlaufs, bei Sound des Pegels), ohne dass sich der Umlauf verlängert. Liefert den neuen Schritt oder -1. */
int insertStep (Phaser&, double t);
/** Entfernt einen Schritt; seine Zeit bekommt der Nachbar. */
void removeStep (Phaser&, int step);
/** Verschiebt das Ende eines Schritts auf t (0..1), der Nachbar gleicht es aus. Der letzte Schritt endet immer mit dem Umlauf. */
void moveStepEnd (Phaser&, int step, double t);

using PhaserPool = std::array<Phaser, numLightPhasers>;

/** Mitgelieferte Effekte nach Platz; dazwischen leere Plätze für eigene. */
constexpr int firstSoundPhaser = 20;
const std::vector<Phaser>& phaserTemplates();
juce::var phaserToVar (const Phaser&);
Phaser phaserFromVar (const juce::var&);

struct BeatNow
{
    double beats = 0.0, bpm = 120.0;
    bool strobe = false;
    std::array<double, 4> sound {};             // Bass, Mitten, Höhen, Gesamt; ohne Strobe-Freigabe schon beruhigt
};

/** Verlauf eines einzelnen Kanals, fertig umgerechnet. Unveränderlich. */
struct Wave
{
    std::vector<double> starts, widths, transitions, values;
    Curve curve = Curve::soft;
    Direction direction = Direction::forward;
    double beats = 4.0, offset = 0.0;
    bool relative = false;                      // Werte sind Abstände zum Grundwert
    int flashes = 0;                            // Anstiege je Umlauf; 0 = nicht begrenzen
    Drive drive = Drive::beat;
    double span = 1.0;                          // bei Sound: so viel lauter als offset ist der letzte Schritt erreicht
    /** Ohne Strobe-Freigabe läuft ein Verlauf mit mehr als drei Blitzen je Sekunde in halbem Tempo, notfalls mehrfach halbiert. */
    double at (const BeatNow&) const;
    double atLevel (double level, bool strobe) const;
};
/** Verteilung: 0 bis unter 1 Umlauf. */
double phaserOffset (const Phaser&, int index, int count);
/** Verlauf einer Funktion mit Werten von 0 bis 1 bzw. -1 bis 1, für eine Lampe und einen Umlauf je Schlag; zum Zeichnen. */
Wave previewWave (const Phaser&, int parameter);
/** channel -1 = gerechneter Dimmer. Leer, wenn der Phaser diesen Kanal nicht betrifft. Dimmer in 0..1, sonst Rohwerte. */
std::shared_ptr<const Wave> makeWave (const Fixture&, int channel, const Phaser&, const Fx&);

/** Beat-Zähler für das Licht. Der Message-Thread führt ihn nach, der Sende-Thread liest und rechnet selbst weiter. */
class Tempo
{
public:
    explicit Tempo (ControlRegistry& r) : speed (r.get ("light.speed")), strobe (r.get ("light.strobe")) {}
    /** deckBeat: Position des tonangebenden Decks, nullptr = frei laufen. */
    void follow (double nowMs, double bpm, const double* deckBeat);
    /** Beginnt jetzt einen Schlag. */
    void align (double nowMs);
    BeatNow at (double nowMs) const;            // mit Tempofaktor
    /** Quelle der Lautstärken; nullptr trennt sie. */
    void setSound (std::function<std::array<double, 4> (bool strobe)>);
    double getBpm() const;
private:
    double beatAt (double nowMs) const { return beat + (nowMs - anchor) * bpm / 60000.0; }
    const Control &speed, &strobe;
    mutable std::mutex lock;
    double anchor = 0.0, beat = 0.0, bpm = 120.0;
    std::function<std::array<double, 4> (bool)> sound;
};
}
