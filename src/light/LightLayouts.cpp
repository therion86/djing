#include "LightManager.h"
#include "core/Text.h"

/** Der Teil des LightManagers für Layouts und Macros. */
namespace dj
{
using namespace light;

void LightManager::connectLayouts()
{
    const auto trigger = [this] (const juce::String& id, std::function<void()> action)
    {
        auto& c = registry.get (id);
        subscriptions.push_back (registry.subscribe (id, [&c, action, last = c.pressCount()] (double) mutable
        {
            if (const auto n = c.pressCount(); n != last) { last = n; action(); }
        }));
    };
    for (int i = 0; i < numLightLayouts; ++i)
        trigger (lightSlotId ("layout", i), [this, i] { pressed ({}, [this, i] (bool) { return addLamps (i, selection); }, [this, i] { showLayout (i); }, false); });
    for (int i = 0; i < numLightMacros; ++i)
        trigger (lightSlotId ("macro", i), [this, i] { runMacro (i); });
}

void LightManager::showLayout (int i)
{
    if (i == shownLayout) return;
    shownLayout = i;
    sendChangeMessage();                        // wird beim nächsten Speichern mitgeschrieben
}

void LightManager::setLayout (int i, Layout l)
{
    std::erase_if (l.items, [this] (auto& item) { return (item.kind == ItemKind::lamp && find (item.lamp) == nullptr) || (item.kind == ItemKind::control && (! isLayoutControl (item.control) || registry.find (item.control) == nullptr)); });
    if ((int) l.items.size() > maxLayoutItems) l.items.resize ((size_t) maxLayoutItems);
    for (auto& item : l.items) item.area = keepInside (item.area);
    if (l == layouts[(size_t) i]) return;
    layouts[(size_t) i] = std::move (l);
    showChanged (false);
}

juce::Result LightManager::addLamps (int i, const std::vector<int>& ids)
{
    if (ids.empty()) return juce::Result::fail (T8 ("Bitte zuerst Lampen auswählen."));
    auto l = layouts[(size_t) i];
    bool any = false;
    for (const int id : ids)
    {
        if (std::any_of (l.items.begin(), l.items.end(), [id] (auto& item) { return item.kind == ItemKind::lamp && item.lamp == id; })) continue;
        if ((int) l.items.size() >= maxLayoutItems) return juce::Result::fail ("Dieses Layout ist voll.");
        LayoutItem item;
        item.lamp = id;
        item.area = freePlace (l, item.area.getWidth(), item.area.getHeight());
        l.items.push_back (std::move (item));
        any = true;
    }
    if (! any) return juce::Result::fail (T8 ("Diese Lampen liegen schon in diesem Layout."));
    setLayout (i, std::move (l));
    return juce::Result::ok();
}

juce::Result LightManager::importImage (const juce::File& source, juce::String& name)
{
    auto image = juce::ImageFileFormat::loadFrom (source);
    if (! image.isValid()) return juce::Result::fail (T8 ("Das Bild ist nicht lesbar. Möglich sind PNG, JPG und GIF."));
    // Verkleinert: Mehr zeigt die Fläche nicht, und das Layout lädt sofort.
    if (const int longest = juce::jmax (image.getWidth(), image.getHeight()); longest > 1920)
        image = image.rescaled (juce::jmax (1, image.getWidth() * 1920 / longest), juce::jmax (1, image.getHeight() * 1920 / longest), juce::Graphics::highResamplingQuality);
    const auto folder = getImageFile ({});
    if (folder.createDirectory().failed()) return juce::Result::fail ("Der Ordner \"bilder\" ist nicht beschreibbar.");
    const auto target = folder.getNonexistentChildFile (juce::File::createLegalFileName (source.getFileNameWithoutExtension()).substring (0, 60), image.hasAlphaChannel() ? ".png" : ".jpg", false);
    bool ok = false;
    {
        juce::FileOutputStream out (target);
        juce::PNGImageFormat png;
        juce::JPEGImageFormat jpg;
        jpg.setQuality (0.9f);
        ok = out.openedOk() && (image.hasAlphaChannel() ? png.writeImageToStream (image, out) : jpg.writeImageToStream (image, out));
        out.flush();
        ok = ok && out.getStatus().wasOk();
    }
    if (! ok) { target.deleteFile(); return juce::Result::fail ("Das Bild konnte nicht gespeichert werden."); }
    name = target.getFileName();
    return juce::Result::ok();
}

juce::File LightManager::getImageFile (const juce::String& name) const
{
    const auto folder = file.getSiblingFile ("bilder");
    return name.isEmpty() ? folder : folder.getChildFile (name);
}

//==============================================================================
void LightManager::setMacro (int i, Macro m)
{
    std::erase_if (m.steps, [this] (auto& s) { return ! isMacroControl (s.control) || registry.find (s.control) == nullptr; });
    if ((int) m.steps.size() > maxMacroSteps) m.steps.resize ((size_t) maxMacroSteps);
    for (auto& s : m.steps)
    {
        s.wait = tidyWait (s.wait);
        const auto& spec = registry.get (s.control).spec;
        s.value = spec.kind == ControlKind::trigger ? 1.0 : spec.kind == ControlKind::toggle ? juce::jlimit (0.0, 2.0, std::round (s.value)) : juce::jlimit (spec.min, spec.max, s.value);
    }
    if (m.name.isEmpty() && ! m.isEmpty()) m.name = "Macro " + juce::String (i + 1);
    if (m.isEmpty()) m = {};
    if (m == macros[(size_t) i]) return;
    macros[(size_t) i] = std::move (m);
    showChanged (false);
}

void LightManager::runMacro (int i)
{
    auto& r = running[(size_t) i];
    if (r.next < r.steps.size()) { r = {}; return sendChangeMessage(); }        // zweiter Druck bricht ab
    if (macros[(size_t) i].isEmpty()) return say ("Macro " + juce::String (i + 1) + " ist noch leer.");
    r = { macros[(size_t) i].steps, 0, clock() };                                // Kopie: Bearbeiten stört den Ablauf nicht
    startTimer (10);
    sendChangeMessage();
}

bool LightManager::anyMacroRunning() const
{
    return std::any_of (running.begin(), running.end(), [] (auto& r) { return r.next < r.steps.size(); });
}

/** Nur aus dem Timer, nie aus einem Registry-Callback: Jeder Schritt muss vor dem nächsten ganz ausgeführt sein. */
void LightManager::advanceMacros()
{
    if (recalling) return;
    const juce::ScopedValueSetter<bool> guard (recalling, true);
    const double now = clock();
    for (auto& r : running)
    {
        bool ran = false;
        while (r.next < r.steps.size() && now >= r.at)
        {
            const auto step = r.steps[r.next++];
            r.at += step.wait * 1000.0;
            auto& c = registry.get (step.control);
            if (c.spec.kind == ControlKind::trigger)
            {
                c.set (0.0);
                c.set (1.0);
                registry.dispatchChanges();
                c.set (0.0);
            }
            else if (c.spec.kind == ControlKind::toggle && step.value > 1.5) c.toggle();
            else c.set (step.value);
            registry.dispatchChanges();
            ran = true;
        }
        if (ran && r.next >= r.steps.size()) { r = {}; sendChangeMessage(); }
    }
}
}
