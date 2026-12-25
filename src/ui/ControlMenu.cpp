#include "ControlMenu.h"

namespace dj
{
namespace
{
/** Platznummer ab 0 aus IDs wie "light.group.3" oder "light.exec.3.go", sonst -1. */
int slotOf (const juce::String& id, const juce::String& prefix) { return id.startsWith (prefix) ? id.substring (prefix.length()).getIntValue() - 1 : -1; }

struct Name { juce::String kind, name; };
Name describe (const ControlRegistry& r, const LightManager& m, const juce::String& id)
{
    const auto pick = [] (const juce::String& kind, int i, const juce::String& name) { return Name { kind, name.isNotEmpty() ? name : kind + " " + juce::String (i + 1) }; };
    if (const int i = slotOf (id, "light.group."); i >= 0) return pick ("Gruppe", i, m.getGroup (i).name);
    if (const int i = slotOf (id, "light.preset."); i >= 0) return pick ("Preset", i, m.getPreset (i).name);
    if (const int i = slotOf (id, "light.phaser."); i >= 0) return pick ("Effekt", i, m.getPhaser (i).name);
    if (const int i = slotOf (id, "light.macro."); i >= 0) return pick ("Macro", i, m.getMacro (i).name);
    if (const int i = slotOf (id, "light.layout."); i >= 0) return pick ("Layout", i, m.getLayout (i).name);
    if (const int i = slotOf (id, "light.exec."); i >= 0)
    {
        const auto what = id.fromLastOccurrenceOf (".", false, false);
        const auto action = what == "go" ? juce::String ("GO") : what == "back" ? T8 ("ZURÜCK") : what == "off" ? juce::String ("AUS") : what == "flash" ? juce::String ("FLASH") : juce::String ("Fader");
        const auto e = pick ("Abspieler", i, m.getExecutor (i).name);
        return { e.kind, e.name + " " + action };
    }
    static const std::pair<const char*, const char*> shorts[] { { "light.output", "AUSGABE" }, { "light.master", "MASTER" }, { "light.blackout", "BLACKOUT" }, { "light.highlight", "Finden" }, { "light.next", "Nächste Lampe" },
        { "light.prev", "Vorige Lampe" }, { "light.all", "Alle Lampen" }, { "light.reset", "Loslassen" }, { "light.clear", "HANDWERTE LEEREN" }, { "light.store", "SPEICHERN" }, { "light.follow", "FOLGT DER MUSIK" },
        { "light.bpm", "BPM" }, { "light.tap", "TAP" }, { "light.songs", "LICHT ZUM SONG" }, { "light.speed", "Tempo der Lichteffekte" }, { "video.blackout", "VIDEO BLACKOUT" } };
    for (auto& [key, text] : shorts) if (id == key) return { {}, T8 (text) };
    for (int p = 0; p < (int) lightParameters.size(); ++p) if (id == lightParameterId (p)) return { T8 ("Gewählte Lampen"), T8 (lightParameters[(size_t) p].name) };
    const auto* c = r.find (id);
    return { {}, c != nullptr ? c->spec.name : id };
}
}

juce::String controlTitle (const ControlRegistry& r, const LightManager& m, const juce::String& id) { return describe (r, m, id).name; }
juce::String controlSentence (const ControlRegistry& r, const LightManager& m, const juce::String& id)
{
    const auto n = describe (r, m, id);
    return n.kind.isEmpty() || n.name.startsWith (n.kind) ? n.name : n.kind + ": " + n.name;
}

juce::PopupMenu controlMenu (const ControlRegistry& r, const LightManager& m, bool macro, std::function<void (const juce::String&)> chosen)
{
    const auto fits = [macro, &r] (const juce::String& id)
    {
        const auto* c = r.find (id);
        return c != nullptr && c->isImplemented() && (macro ? light::isMacroControl (id) : light::isLayoutControl (id) && c->spec.kind != ControlKind::stepped);
    };
    const auto add = [&] (juce::PopupMenu& menu, const juce::String& id, const juce::String& text) { if (fits (id)) menu.addItem (text, [chosen, id] { chosen (id); }); };
    juce::PopupMenu menu;
    const auto pool = [&] (const char* title, const char* kind, int count, auto&& used)
    {
        juce::PopupMenu sub;
        for (int i = 0; i < count; ++i)
            if (used (i)) add (sub, lightSlotId (kind, i), juce::String (i + 1) + "  " + controlTitle (r, m, lightSlotId (kind, i)));
        if (sub.getNumItems() == 0) sub.addItem ("Noch nichts gespeichert", false, false, [] {});
        menu.addSubMenu (title, sub);
    };
    pool ("Gruppe", "group", numLightGroups, [&m] (int i) { return ! m.getGroup (i).ids.empty(); });
    pool ("Preset", "preset", numLightPresets, [&m] (int i) { return ! m.getPreset (i).isEmpty(); });
    pool ("Effekte", "phaser", numLightPhasers, [&m] (int i) { return ! m.getPhaser (i).isEmpty(); });
    juce::PopupMenu executors;
    for (int i = 0; i < numLightExecutors; ++i)
    {
        juce::PopupMenu sub;
        for (auto& [what, title] : { std::pair { "go", "GO" }, { "back", "Zurück" }, { "off", "Aus" }, { "flash", "Flash" }, { "fader", "Fader" } }) add (sub, executorId (i, what), T8 (title));
        const auto& e = m.getExecutor (i);
        executors.addSubMenu (juce::String (i + 1) + "  " + (e.cues.empty() ? juce::String ("leer") : e.name), sub);
    }
    menu.addSubMenu ("Abspieler", executors);
    if (! macro) pool ("Macro", "macro", numLightMacros, [&m] (int i) { return ! m.getMacro (i).isEmpty(); });
    pool ("Layout wechseln", "layout", numLightLayouts, [] (int) { return true; });
    menu.addSeparator();
    juce::PopupMenu general, values, video, layers[numVideoLayers + 1];
    for (auto& c : r.all())
    {
        const auto& id = c->spec.id;
        if (id.startsWith ("light.sel.")) add (values, id, controlTitle (r, m, id));
        else if (id.startsWith ("light.") && ! id.containsAnyOf ("0123456789")) add (general, id, c->spec.name);
        else if (id.startsWith ("video.song.")) add (layers[0], id, c->spec.name);
        else if (id.startsWith ("video.layer.") || id.startsWith ("video.clip.")) add (layers[juce::jlimit (1, numVideoLayers, id.fromFirstOccurrenceOf (".", false, false).fromFirstOccurrenceOf (".", false, false).getIntValue())], id, c->spec.name);
        else if (id.startsWith ("video.")) add (video, id, c->spec.name);
    }
    menu.addSubMenu ("Licht allgemein", general);
    menu.addSubMenu (T8 ("Regler der gewählten Lampen"), values);
    if (video.getNumItems() > 0) menu.addSubMenu ("Video", video);
    for (int i = 0; i <= numVideoLayers; ++i)
        if (layers[i].getNumItems() > 0) menu.addSubMenu (i == 0 ? juce::String ("Songvideo") : "Video-Layer " + juce::String (i), layers[i]);
    return menu;
}
}
