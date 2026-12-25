#pragma once
#include "AudioDevices.h"
#include "TrackLoader.h"

namespace dj
{
class MusicLibrary;
class NowPlaying;
class VideoManager;
class ControllerManager;
class LightManager;

/** Was die Oberfläche von Audio-Teil und Bibliothek braucht. */
struct AudioServices
{
    AudioEngine& engine;
    TrackLoader& loader;
    AudioDevices& devices;
    MusicLibrary& library;
    NowPlaying& nowPlaying;
    ControllerManager& controllers;
    VideoManager& video;
    LightManager& light;
    ControlRegistry& controls;
};
}
