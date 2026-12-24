#pragma once
#include <juce_core/juce_core.h>
#include <atomic>
#include <functional>
#include <memory>
#include <unordered_map>
#include <vector>

namespace dj
{
enum class ControlKind { trigger, toggle, continuous, stepped };

struct ControlSpec
{
    juce::String id;            // stabil, z. B. "deck.1.play"; wird in Mappings gespeichert
    juce::String name;          // Anzeigename
    ControlKind kind = ControlKind::continuous;
    double min = 0.0, max = 1.0, defaultValue = 0.0;
    int phase = 0;              // Entwicklungsphase, in der die Funktion geplant ist
};

/** Ein bedienbarer Parameter. get()/set() sind lock-frei und aus jedem Thread erlaubt. */
class Control
{
public:
    explicit Control (ControlSpec s);

    const ControlSpec spec;

    double get() const noexcept { return value.load (std::memory_order_relaxed); }
    bool isOn() const noexcept  { return get() >= 0.5; }
    void set (double newValue) noexcept;
    void toggle() noexcept      { set (isOn() ? 0.0 : 1.0); }

    /** Zählt jeden Wechsel 0 -> 1. Damit erkennt die Audio-Engine auch Tastendrücke,
        die zwischen zwei Audioblöcken bereits wieder losgelassen wurden. */
    std::uint32_t pressCount() const noexcept { return presses.load (std::memory_order_acquire); }

    /** Nur true, wenn ein Modul die Funktion tatsächlich ausführt. */
    bool isImplemented() const noexcept { return implemented.load (std::memory_order_relaxed); }

private:
    friend class ControlRegistry;
    std::atomic<double> value;
    std::atomic<std::uint32_t> presses { 0 };
    std::atomic<bool> dirty { false }, implemented { false };
};

/** Solange gesetzt, wählt ein Klick auf ein Bedienelement es zum Anlernen aus, statt es auszulösen. */
struct LearnMode
{
    std::function<void (Control&)> select;
    std::function<int (const Control&)> state;      // 0 frei, 1 belegt, 2 ausgewählt
};

/**
    Gemeinsame Schaltstelle zwischen UI, MIDI/HID und den Engines.

    Alle Controls werden beim Start registriert, danach bleibt die Menge unverändert.
    Engines halten sich Control-Referenzen und lesen sie lock-frei; Listener werden
    ausschließlich in dispatchChanges() auf dem aufrufenden (UI-)Thread benachrichtigt.
*/
class ControlRegistry
{
public:
    using Callback = std::function<void (double)>;

    /** Hält ein Listener-Abo am Leben. */
    using Subscription = std::shared_ptr<Callback>;

    Control& add (ControlSpec);
    Control* find (const juce::String& id) const;
    Control& get (const juce::String& id) const;    // unbekannte ID = Programmierfehler

    /** Wird vom ausführenden Modul aufgerufen. '*' ist als Platzhalter erlaubt. */
    int markImplemented (const juce::String& wildcard);

    [[nodiscard]] Subscription subscribe (const juce::String& id, Callback);
    void dispatchChanges();

    // Nur UI-Thread
    void setLearnMode (std::shared_ptr<const LearnMode> m) { learnMode = std::move (m); }
    std::shared_ptr<const LearnMode> getLearnMode() const  { return learnMode; }

    const std::vector<std::unique_ptr<Control>>& all() const noexcept { return controls; }

private:
    std::shared_ptr<const LearnMode> learnMode;
    std::vector<std::unique_ptr<Control>> controls;
    std::unordered_map<juce::String, Control*> byId;
    std::unordered_map<const Control*, std::vector<std::weak_ptr<Callback>>> listeners;
};
}
