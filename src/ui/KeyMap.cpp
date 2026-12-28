#include "KeyMap.h"
#include "core/ControlCatalog.h"
#include "core/Text.h"

namespace dj
{
namespace
{
using K = juce::KeyPress;
using M = juce::ModifierKeys;

juce::String settingFor (const juce::String& id) { return "keys." + id; }

/** Nur Tastaturtasten zählen; eine gedrückte Maustaste darf kein Kürzel sperren. */
bool same (const K& a, const K& b)
{
    return a.isValid() && b.isValid()
        && K (a.getKeyCode(), a.getModifiers().withoutMouseButtons(), 0) == K (b.getKeyCode(), b.getModifiers().withoutMouseButtons(), 0);
}
}

const std::vector<KeyMap::Action>& KeyMap::actions()
{
    static const auto all = []
    {
        std::vector<Action> list;
        const auto standard = [] (int deck, const juce::String& what) -> K
        {
            if (deck > 1) return {};
            if (what == "load") return { deck == 0 ? 'Q' : 'A', M::ctrlModifier, 0 };
            const int i = juce::StringArray { "cue", "play", "bar.forward", "bar.back" }.indexOf (what);
            return i < 0 ? K() : K (deck == 0 ? "QWER"[i] : "ASDF"[i], M(), 0);
        };
        for (auto* what : { "cue", "play", "bar.forward", "bar.back", "load", "sync", "keylock", "slip", "loop.active", "loop.half", "loop.double", "loop.roll", "bend.down", "bend.up",
                            "hotcue.1", "hotcue.2", "hotcue.3", "hotcue.4", "hotcue.5", "hotcue.6", "hotcue.7", "hotcue.8" })
            for (int d = 0; d < numDecks; ++d)
                list.push_back ({ deckId (d, what), standard (d, what) });

        const char* const windows[] { "ui.show.waves", "ui.fourdecks", "ui.show.mixer", "ui.show.effects", "ui.show.library", "ui.show.video", "nowplaying.on", "video.output", "ui.show.light", "light.blackout" };
        for (int i = 0; i < 10; ++i)
            list.push_back ({ windows[i], K ('0' + i, M::ctrlModifier, 0) });
        list.push_back ({ "ui.fullscreen", K (K::F11Key) });
        list.push_back ({ "video.blackout", {} });
        return list;
    }();
    return all;
}

juce::KeyPress KeyMap::get (const Action& a) const
{
    const auto v = settings.get (settingFor (a.id), {});
    if (v.isVoid()) return a.standard;
    const auto parts = juce::StringArray::fromTokens (v.toString(), " ", {});
    return parts.size() == 2 ? K (parts[0].getIntValue(), M (parts[1].getIntValue()).withoutMouseButtons(), 0) : K();
}

juce::KeyPress KeyMap::get (const juce::String& id) const
{
    for (auto& a : actions())
        if (a.id == id) return get (a);
    return {};
}

bool KeyMap::isChanged (const juce::String& id) const { return ! settings.get (settingFor (id), {}).isVoid(); }

juce::String KeyMap::find (const juce::KeyPress& key) const
{
    for (const bool changed : { true, false })      // eigene Belegungen gehen vor Standardtasten
        for (auto& a : actions())
            if (isChanged (a.id) == changed && same (get (a), key)) return a.id;
    // Zweite Taste zum Laden, solange die erste nicht geändert ist
    for (int d = 0; d < 2; ++d)
        if (! isChanged (deckId (d, "load")) && same (K (d == 0 ? K::leftKey : K::rightKey, M::shiftModifier, 0), key)) return deckId (d, "load");
    return {};
}

juce::String KeyMap::whyReserved (const juce::KeyPress& key)
{
    const int code = key.getKeyCode();
    const auto mods = key.getModifiers();
    if (code == K::escapeKey)
        return T8 ("Esc beendet Lernmodus und Vollbild.");
    if (same (key, K ('f', M::ctrlModifier, 0)))
        return "Strg+F ist die Suche.";
    if (code == K::F4Key && mods.isAltDown())
        return T8 ("Alt+F4 schließt das Fenster.");
    if (code == K::deleteKey || code == K::backspaceKey
        || (! mods.isCtrlDown() && ! mods.isAltDown()
            && (code == K::upKey || code == K::downKey || code == K::returnKey || code == K::homeKey || code == K::endKey || code == K::pageUpKey || code == K::pageDownKey)))
        return describe (key) + T8 (" braucht die Bibliothek.");
    return {};
}

juce::String KeyMap::assign (const juce::String& id, const juce::KeyPress& key)
{
    juce::String previous;
    for (auto& a : actions())
        if (a.id != id && same (get (a), key))
        {
            settings.set (settingFor (a.id), "");
            previous = a.id;
        }
    for (auto& a : actions())
        if (a.id == id)
        {
            const bool standard = same (key, a.standard) || (! key.isValid() && ! a.standard.isValid());
            settings.set (settingFor (id), standard ? juce::var()
                                         : ! key.isValid() ? juce::var ("")
                                         : juce::var (juce::String (key.getKeyCode()) + " " + juce::String (key.getModifiers().withoutMouseButtons().getRawFlags())));
        }
    return previous;
}

void KeyMap::resetAll()
{
    for (auto& a : actions())
        if (isChanged (a.id)) settings.set (settingFor (a.id), {});
}

juce::String KeyMap::describe (const juce::KeyPress& key)
{
    if (! key.isValid()) return {};
    juce::String text;
    const auto mods = key.getModifiers();
    if (mods.isCtrlDown())  text << "Strg+";
    if (mods.isAltDown())   text << "Alt+";
    if (mods.isShiftDown()) text << "Umschalt+";

    const int code = key.getKeyCode();
    const std::pair<int, const char*> names[] { { K::leftKey, "←" }, { K::rightKey, "→" }, { K::upKey, "↑" }, { K::downKey, "↓" }, { K::spaceKey, "Leertaste" }, { K::returnKey, "Enter" }, { K::tabKey, "Tab" },
                                                { K::insertKey, "Einfg" }, { K::deleteKey, "Entf" }, { K::backspaceKey, "Rücktaste" }, { K::homeKey, "Pos1" }, { K::endKey, "Ende" }, { K::pageUpKey, "Bild↑" }, { K::pageDownKey, "Bild↓" },
                                                { K::numberPadAdd, "Num +" }, { K::numberPadSubtract, "Num -" }, { K::numberPadMultiply, "Num *" }, { K::numberPadDivide, "Num /" }, { K::numberPadDecimalPoint, "Num ," } };
    for (auto& [c, name] : names)
        if (c == code) return text + T8 (name);
    for (int i = 0; i < 10; ++i)
        if (code == K::numberPad0 + i) return text + "Num " + juce::String (i);
    if (code > 32 && code < 0x10000)
        return text + juce::String::charToString (juce::CharacterFunctions::toUpperCase ((juce::juce_wchar) code));
    return text + K (code).getTextDescription();        // F1 bis F24 und Sondertasten
}
}
