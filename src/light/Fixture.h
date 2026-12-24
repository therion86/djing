#pragma once
#include <juce_core/juce_core.h>
#include <array>
#include <memory>
#include <optional>
#include <vector>

/** Lampen als reine Daten: Gerätetypen, Kanäle und die Übersetzung von Bedienwerten in DMX-Werte. */
namespace dj::light
{
/** Bereich eines Kanals mit eigener Wirkung. attribute ist ein GDTF-Name, z. B. "Dimmer" oder "Shutter1Strobe". */
struct ChannelFunction
{
    juce::String attribute, name;
    juce::uint32 from = 0, to = 255;            // einschließlich, in der Auflösung des Kanals
    double physicalFrom = 0.0, physicalTo = 1.0;
    bool isStrobe() const { return attribute.containsIgnoreCase ("strobe"); }
};

struct Channel
{
    juce::String name;
    juce::String key;                           // eindeutig im Modus, z. B. "Pan" oder "ColorAdd_R#2"; finish() vergibt ihn
    std::vector<int> offsets;                   // Adressen ab 1 innerhalb der Lampe, grob zuerst; bis zu vier
    juce::uint32 standard = 0;
    juce::uint32 open = 0;                      // Shutter offen, kein Blitzen; sonst gleich standard
    std::vector<ChannelFunction> functions;     // aufsteigend nach from
    bool softDimmed = false;                    // Farbe ohne Dimmerkanal: Djing rechnet Dimmer und Master hinein

    juce::uint32 maximum() const { return offsets.size() >= 4 ? 0xffffffffu : (1u << (8 * offsets.size())) - 1u; }
    const ChannelFunction* functionAt (juce::uint32 raw) const;
    const ChannelFunction* find (const juce::StringArray& attributes) const;
    const ChannelFunction* findStrobe() const;
};

struct Mode
{
    juce::String name;
    std::vector<Channel> channels;
    int footprint = 0;                          // belegte DMX-Adressen
    bool hasDimmer = false, hasColour = false;  // hasColour: additive Farben
    bool hasSoftDimmer = false;                 // mindestens ein Kanal ist softDimmed
    void finish();                              // rechnet die abgeleiteten Werte aus
};

/** Ein DMX-Kanal eines selbst angelegten Typs. */
struct Slot
{
    juce::String function { "Dimmer" };         // Schlüssel aus slotFunctions()
    int standard = 0;
    bool operator== (const Slot&) const = default;
};
struct SlotFunction { const char* key; const char* label; };
/** Auswahl für eigene Lampen. "…Fine" ist das niederwertige Byte eines 16-Bit-Kanals. */
const std::vector<SlotFunction>& slotFunctions();
Mode modeFromSlots (const juce::String& name, const std::vector<Slot>&);
/** Lesbarer Name zu einem GDTF-Attribut, sonst das Attribut selbst. */
juce::String attributeLabel (const juce::String& attribute);

struct FixtureType
{
    juce::String key, manufacturer, name;       // key: "builtin:…", "eigen:…", "gdtf:<GUID>" oder "ma2:…"
    std::vector<std::shared_ptr<const Mode>> modes;
    std::vector<Slot> slots;                    // nur bei eigenen und mitgelieferten Typen
    juce::File file;
    juce::StringArray notes;                    // was beim Einlesen nicht übernommen wurde
    bool isCustom() const { return key.startsWith ("eigen:"); }
    juce::String title() const { return manufacturer.isEmpty() ? name : manufacturer + " " + name; }
    std::shared_ptr<const Mode> findMode (const juce::String&) const;
};

std::vector<std::shared_ptr<const FixtureType>> builtInTypes();

/** Liest die description.xml einer GDTF-Datei. Bei Fehlern leer, error nennt den Grund. */
std::shared_ptr<const FixtureType> readGdtf (const juce::File&, juce::String& error);
std::shared_ptr<const FixtureType> parseGdtf (const juce::String& xml, juce::String& error);

/** grandMA2: .xml aus dem Export oder .xmlp aus der Bibliothek des Pults. */
std::shared_ptr<const FixtureType> readMa (const juce::File&, juce::String& error);
std::shared_ptr<const FixtureType> parseMa (const juce::String& xml, juce::String& error);
/** GDTF oder MA, je nach Dateiendung. */
std::shared_ptr<const FixtureType> readFixtureFile (const juce::File&, juce::String& error);
/** Fixture-Ordner der neuesten auf diesem PC installierten grandMA2 onPC, sonst leer. */
juce::File findMaLibrary();

juce::var typeToVar (const FixtureType&);       // nur eigene Typen
std::shared_ptr<const FixtureType> typeFromVar (const juce::var&);


struct Wave;
/** Verweis eines Kanals auf seinen Phaser. */
struct Fx
{
    int phaser = 0;                             // Platznummer ab 1, 0 = kein Effekt
    int index = 0, count = 1;                   // Stelle der Lampe in der Auswahl
    bool operator== (const Fx&) const = default;
};

/** Woher der Wert eines Kanals kommt. */
struct Touch
{
    enum State : juce::uint8 { none, hand, cue };
    State state = none;
    int preset = 0;                             // bei hand: Platznummer des Presets, sonst 0
    Fx fx;                                      // bei hand
    std::shared_ptr<const Wave> wave;           // fertig gerechneter Phaser; ohne ihn steht der Wert
    double base = 0.0;                          // mit wave: Grundwert, auch wenn values gerade etwas anderes zeigt
};

/** Eine Lampe an ihrer DMX-Adresse samt aktueller Werte. */
struct Fixture
{
    int id = 0;
    juce::String name, typeKey, modeName;
    std::shared_ptr<const Mode> mode;           // leer, wenn der Typ fehlt; die Lampe sendet dann nichts
    int universe = 1, address = 1;
    bool invertPan = false, invertTilt = false, highlight = false;
    double virtualDimmer = 0.0;                 // für Lampen ohne eigenen Dimmerkanal
    std::vector<juce::uint32> values;           // je Kanal
    std::vector<Touch> touched;                 // je Kanal
    Touch dimmerTouched;                        // für virtualDimmer

    void reset();                               // Ruhewerte, nichts mehr von Hand
    void release();                             // Handwerte aufgeben, Werte bleiben bis zur nächsten Berechnung
    void touch (const std::vector<int>& channels, int preset = 0);     // -1 = virtualDimmer
    bool isTouched() const;
    bool isAnimated() const;                    // Handwerte mit laufendem Phaser
    int lastAddress() const { return address + (mode != nullptr ? mode->footprint : 1) - 1; }
};

/** Bedienwerte für ausgewählte Lampen; gleiche Reihenfolge wie lightParameters im ControlCatalog. */
bool supports (const Fixture&, int parameter);
bool setParameter (Fixture&, int parameter, double value);
std::optional<double> getParameter (const Fixture&, int parameter);
/** Kanäle, die ein Bedienwert stellt; -1 = virtualDimmer. */
std::vector<int> channelsFor (const Fixture&, int parameter);

/** Räder, Shutter und Programme springen: Zwischenwerte zeigten sonst fremde Farben oder Blitze. */
bool fades (const juce::String& attribute);
// Helligkeit eines Dimmerkanals von 0 bis 1, auch bei umgekehrtem Dimmer
bool isDimmerValue (const Channel&, juce::uint32 raw);
double dimmerLevel (const Channel&, juce::uint32 raw);
juce::uint32 dimmerRaw (const Channel&, double level);

using Universe = std::array<juce::uint8, 512>;
struct RenderOptions { double master = 1.0; bool blackout = false, strobe = false; };
/** Schreibt die Werte einer Lampe in ihr Universum. Blackout und Strobosperre gelten immer, auch bei highlight. */
void render (const Fixture&, const RenderOptions&, Universe&);
}
