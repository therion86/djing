#pragma once
#include "audio/AudioServices.h"
#include "controllers/ControllerManager.h"
#include "core/ControlCatalog.h"
#include "library/MusicLibrary.h"
#include "light/LightSync.h"
#include "settings/SettingsManager.h"
#include "ui/Theme.h"
#include "video/NowPlaying.h"
#include "video/VideoManager.h"

namespace dj
{
/** Besitzt alle langlebigen Dienste in definierter Reihenfolge. */
struct AppContext
{
    explicit AppContext (const juce::File& dataDir)
        : settings (dataDir.getChildFile ("settings.json")), library (dataDir.getChildFile ("library.db"))
    {
        registry.markImplemented ("ui.*");

        // Oberfläche und Mixer-Grundeinstellungen laden und bei jeder Änderung speichern.
        // Fader und EQs starten bewusst neutral.
        const juce::StringArray remembered { "mixer.master", "mixer.booth", "mixer.ch.1.xfader", "mixer.ch.2.xfader", "mixer.ch.3.xfader", "mixer.ch.4.xfader", "mixer.phones", "mixer.cuemix", "mixer.crossfader.curve", "mixer.limiter", "mixer.limiter.ceiling", "light.follow", "light.songs" };
        // Vom Video bleiben Aussehen und Arbeitsweise erhalten. Ausgabe, Blackout und Stroboskop sind beim Start immer aus.
        const juce::StringArray transient { "video.crossfader", "video.blackout", "video.strobe", "video.output", "video.master", "video.next", "video.testpattern" };
        const auto keeps = [&] (const ControlSpec& s)
        {
            return s.id.startsWith ("ui.") || remembered.contains (s.id)
                || (s.id.startsWith ("video.") && s.kind != ControlKind::trigger && ! transient.contains (s.id) && ! s.id.endsWith (".opacity"));
        };
        for (auto& c : registry.all())
            if (keeps (c->spec))
            {
                const auto id = c->spec.id;
                if (settings.contains (id))
                    c->set ((double) settings.get (id, c->get()));
                persistence.push_back (registry.subscribe (id, [this, id] (double v) { settings.set (id, v); }));
            }
        video.getAudioLatencyMs = [this] { return devices.getLatencyMs(); };
        lightSync.getAudioLatencyMs = video.getAudioLatencyMs;
        library.onTagsWritten = [this] (const LibraryTrack& t) { loader.rename (t.stored.id, t.stored.title, t.stored.artist); };
    }

    Theme theme;
    SettingsManager settings;
    MusicLibrary library;
    ControlRegistry registry { makeRegistry() };
    AudioEngine engine { registry };
    TrackLoader loader { engine, registry, &library };
    NowPlaying nowPlaying { registry, engine, loader, library, settings };
    VideoManager video { registry, engine, loader, library, settings, nowPlaying };
    ControllerManager controllers { registry, engine, loader, settings.getFile().getSiblingFile ("controllers") };
    LightManager light { registry, settings.getFile().getParentDirectory() };
    LightSync lightSync { registry, engine, loader, library, nowPlaying, light };
    AudioDevices devices { engine, registry, settings };    // zuletzt: stoppt den Audio-Callback zuerst
    AudioServices audio { engine, loader, devices, library, nowPlaying, controllers, video, light, registry };
    std::vector<ControlRegistry::Subscription> persistence;
    juce::Array<juce::File> startTracks;    // --track-a bis --track-d

private:
    static ControlRegistry makeRegistry()
    {
        ControlRegistry r;
        registerAllControls (r);
        return r;
    }
};
}
