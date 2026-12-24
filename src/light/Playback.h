#pragma once
#include "Phaser.h"

/** Gespeichertes Licht: Werte je Lampe, Gruppen, Presets, Cues und ihre Überblendung. */
namespace dj::light
{
/** Wert eines Kanals von 0 bis 1 über seinen ganzen Bereich. preset > 0: stammt von dort und folgt dessen Änderungen. */
struct Stored
{
    double value = 0.0;
    int preset = 0;                             // Platznummer ab 1
    Fx fx;                                      // mit Phaser ist value der Grundwert
    bool operator== (const Stored&) const = default;
};
/** Schlüssel ist Channel::key, dadurch übersteht ein Wert auch den Wechsel des Modus. */
using Values = std::map<juce::String, Stored>;
using Look = std::map<int, Values>;             // nach Fixture::id

enum class Category { all, dimmer, colour, position, beam };
juce::String categoryName (Category);
Category categoryOf (const juce::String& key);
/** Gemeinsame Art aller Werte; gemischt = all. */
Category categoryOf (const Look&);

struct Group  { juce::String name; std::vector<int> ids; };
struct Preset { juce::String name; Look look; bool isEmpty() const { return look.empty(); } };
struct Cue
{
    juce::String name;
    double fade = 1.0;                          // Sekunden
    double follow = -1.0;                       // Sekunden nach der Überblendung bis zum nächsten Cue; negativ = wartet auf Go
    Look look;
    int id = 0;                                 // bleibt beim Umordnen gleich, je Executor eindeutig
};
struct Executor
{
    juce::String name;
    double offFade = 1.0;
    bool loop = true;
    std::vector<Cue> cues;
    int current = -1;                           // läuft gerade; -1 = aus
    double nextAt = 0.0;                        // Zeitpunkt des automatischen Weiterschaltens, 0 = keiner
    int nextId = 1;                             // Kennung des nächsten neuen Cues
    int indexOf (int id) const { for (size_t i = 0; i < cues.size(); ++i) if (cues[i].id == id) return (int) i; return -1; }
};

/** Von Hand gesetzte Werte einer Lampe, optional nur eine Art. */
Values takeHand (const Fixture&, Category);
/** Setzt gespeicherte Werte als Handwerte. preset > 0 überschreibt die Herkunft. */
void applyByHand (Fixture&, const Values&, int preset = 0);
/** Überträgt Helligkeit und Farbe auf eine andere Bauart; false, wenn nichts davon passt. */
bool applyConverted (Fixture&, const Fixture& source, const Values&);

/** Ein laufender Executor, fertig auf Kanäle aufgelöst. Unveränderlich; der Sende-Thread rechnet daraus jedes Bild selbst. */
struct Layer
{
    struct Move
    {
        size_t fixture = 0;
        int channel = -1;                       // -1 = gerechneter Dimmer
        bool level = false;                     // Helligkeit: from/to von 0 bis 1, sonst Rohwerte
        bool hasTarget = true;                  // ohne Ziel gibt der Executor den Kanal frei
        double from = 0.0, to = 0.0;
        std::shared_ptr<const Wave> fromWave, toWave;   // läuft um from bzw. to
    };
    int executor = 0;
    double startMs = 0.0, durationMs = 0.0;
    bool releasing = false;
    const Control* fader = nullptr;             // wirkt sofort, auch bei blockierter Oberfläche
    const Control* flash = nullptr;
    std::vector<Move> moves;

    double progress (double now) const { return durationMs <= 0.0 ? 1.0 : juce::jlimit (0.0, 1.0, (now - startMs) / durationMs); }
    double level() const { return flash != nullptr && flash->isOn() ? 1.0 : fader != nullptr ? fader->get() : 1.0; }
    bool isAnimated() const { return std::any_of (moves.begin(), moves.end(), [] (auto& m) { return m.fromWave != nullptr || m.toWave != nullptr; }); }
};
using Layers = std::vector<std::shared_ptr<const Layer>>;
struct Moment { double now = 0.0; BeatNow beat; };

/** Rechnet die Phaser der Handwerte fertig; ein leerer Platz macht den Wert zum Standbild. */
void bindWaves (Fixture&, const PhaserPool&);
/** Grundwerte statt der gerade laufenden Bewegung, für die Regler. */
Fixture withBases (const Fixture&);

/** Trägt die laufenden Executoren ein: bei der Helligkeit gewinnt der höchste Wert, sonst der zuletzt gestartete. Handwerte bleiben. */
void compose (std::vector<Fixture>&, const Layers&, const Moment&);

/** Neue Ebene für einen Executor. Beginnt bei dem, was gerade zu sehen ist. */
std::shared_ptr<Layer> makeLayer (const std::vector<Fixture>&, const Layers& running, const Layer* previous, const Look& target, const PhaserPool&, const Moment&);
/** Dieselbe Ebene auf dem Weg nach dunkel. */
std::shared_ptr<Layer> makeRelease (const std::vector<Fixture>&, const Layers& running, const Layer& previous, const Moment&);

juce::var lookToVar (const Look&);
Look lookFromVar (const juce::var&);
}
