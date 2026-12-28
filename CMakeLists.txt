cmake_minimum_required(VERSION 3.22)
project(Djing VERSION 1.5.0 LANGUAGES C CXX)

# Djing wird nie ins System installiert; auch "install" bliebe im Projekt.
set(CMAKE_INSTALL_PREFIX "${CMAKE_BINARY_DIR}/install" CACHE PATH "" FORCE)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Statische Laufzeit: die .exe läuft ohne VC-Redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/external/juce/CMakeLists.txt")
    message(FATAL_ERROR "JUCE fehlt. Bitte scripts/build.ps1 verwenden, es laedt die Abhaengigkeiten ins Projekt.")
endif()
add_subdirectory(external/juce EXCLUDE_FROM_ALL)

add_library(djing_options INTERFACE)
target_link_libraries(djing_options INTERFACE juce::juce_audio_devices juce::juce_audio_formats juce::juce_dsp
    psapi mfplat mfreadwrite mfuuid ole32 propsys shell32 shlwapi winsqlite3 d3d11 dxgi d2d1 dwrite windowscodecs hid setupapi d3dcompiler pdh ws2_32 iphlpapi)
target_include_directories(djing_options SYSTEM INTERFACE
    external/signalsmith-stretch external/signalsmith-linear/include)
target_compile_options(djing_options INTERFACE /utf-8 /permissive-)
option(DJING_ASAN "Mit AddressSanitizer bauen (nur zur Fehlersuche)" OFF)
if(DJING_ASAN)
    target_compile_options(djing_options INTERFACE /fsanitize=address /Zi)
    target_link_options(djing_options INTERFACE /DEBUG /INCREMENTAL:NO)
endif()
target_compile_definitions(djing_options INTERFACE
    JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_ASIO=1 JUCE_USE_MP3AUDIOFORMAT=0 JUCE_USE_WINDOWS_MEDIA_FORMAT=0 NOMINMAX WIN32_LEAN_AND_MEAN)

# Quellen ohne UI. JUCE-Module werden je Endprodukt kompiliert, daher Quelllisten statt statischer Libs.
set(DJING_CORE_SOURCES
    src/core/ControlRegistry.cpp
    src/core/ControlCatalog.cpp
    src/settings/SettingsManager.cpp
    src/diagnostics/PerformanceMonitor.cpp
    src/diagnostics/GpuMonitor.cpp
    src/audio/DeckEngine.cpp
    src/audio/AudioAlign.cpp
    src/audio/TrackAnalyzer.cpp
    src/audio/EffectsEngine.cpp
    src/audio/MixerEngine.cpp
    src/audio/AudioEngine.cpp
    src/audio/SoundLevels.cpp
    src/audio/AudioDecoder.cpp
    src/audio/TrackLoader.cpp
    src/audio/AudioDevices.cpp
    src/library/DatabaseManager.cpp
    src/library/MetadataReader.cpp
    src/library/TagWriter.cpp
    src/library/FolderScanner.cpp
    src/library/MusicLibrary.cpp
    src/library/PlaylistFile.cpp
    src/library/PlaylistTransfer.cpp
    src/video/ClipPlayer.cpp
    src/video/VideoCompositor.cpp
    src/video/ProjectionMapping.cpp
    src/video/MappingRenderer.cpp
    src/video/VideoEngine.cpp
    src/video/VideoManager.cpp
    src/video/OutputRenderer.cpp
    src/video/OutputWindow.cpp
    src/video/NowPlaying.cpp
    src/light/Fixture.cpp
    src/light/Gdtf.cpp
    src/light/MaFixture.cpp
    src/light/Phaser.cpp
    src/light/Playback.cpp
    src/light/DmxOutput.cpp
    src/light/LightManager.cpp
    src/light/LightShow.cpp
    src/light/Layout.cpp
    src/light/LightLayouts.cpp
    src/light/LightSync.cpp
    src/controllers/Mapping.cpp
    src/controllers/HidDevice.cpp
    src/controllers/KontrolS4Mk3.cpp
    src/controllers/ControllerProfile.cpp
    src/controllers/ControllerManager.cpp
    src/ui/LayoutEngine.cpp)

juce_add_gui_app(Djing PRODUCT_NAME "Djing" COMPANY_NAME "Djing"
    ICON_BIG "${CMAKE_SOURCE_DIR}/resources/icon.png"
    VERSION ${PROJECT_VERSION} NEEDS_WEB_BROWSER FALSE NEEDS_CURL FALSE)
target_sources(Djing PRIVATE
    ${DJING_CORE_SOURCES}
    src/ui/Theme.cpp
    src/ui/BoundControls.cpp
    src/ui/WaveformView.cpp
    src/ui/ParallelWaves.cpp
    src/ui/AudioSettingsPage.cpp
    src/ui/DeckPanel.cpp
    src/ui/MixerPanel.cpp
    src/ui/EffectsPanel.cpp
    src/ui/GridEditor.cpp
    src/ui/NowPlayingPage.cpp
    src/ui/KeyMap.cpp
    src/ui/KeyboardPage.cpp
    src/ui/LibraryPage.cpp
    src/ui/ControllerPage.cpp
    src/ui/LibraryPanel.cpp
    src/ui/VideoPanel.cpp
    src/ui/VideoDialogs.cpp
    src/ui/VideoFitView.cpp
    src/ui/VideoPage.cpp
    src/ui/MappingEditor.cpp
    src/ui/LightWindow.cpp
    src/ui/LightShowPage.cpp
    src/ui/CurveEditor.cpp
    src/ui/PhaserPage.cpp
    src/ui/ControlMenu.cpp
    src/ui/LayoutPage.cpp
    src/ui/MacroPage.cpp
    src/ui/SongLightEditor.cpp
    src/ui/Bars.cpp
    src/ui/SettingsView.cpp
    src/ui/MainComponent.cpp
    src/ui/MainWindow.cpp
    src/app/SelfTest.cpp
    src/app/SessionGuard.cpp
    src/app/StressTest.cpp
    src/app/Main.cpp)
target_include_directories(Djing PRIVATE src)
target_compile_definitions(Djing PRIVATE
    JUCE_APPLICATION_NAME_STRING="$<TARGET_PROPERTY:Djing,JUCE_PRODUCT_NAME>"
    JUCE_APPLICATION_VERSION_STRING="$<TARGET_PROPERTY:Djing,JUCE_VERSION>")
target_link_libraries(Djing PRIVATE djing_options
    juce::juce_gui_basics
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

enable_testing()
juce_add_console_app(DjingTests PRODUCT_NAME "DjingTests")
target_sources(DjingTests PRIVATE ${DJING_CORE_SOURCES} tests/TestMain.cpp tests/CoreTests.cpp tests/AudioTests.cpp tests/DjTests.cpp tests/LibraryTests.cpp tests/NowPlayingTests.cpp tests/ControllerTests.cpp tests/VideoTests.cpp tests/VideoEngineTests.cpp tests/MappingTests.cpp tests/LightTests.cpp tests/AlignTests.cpp tests/DiagnosticTools.cpp tests/DeviceTest.cpp)
target_include_directories(DjingTests PRIVATE src)
target_link_libraries(DjingTests PRIVATE djing_options
    juce::juce_events juce::juce_graphics
    juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)
target_compile_definitions(DjingTests PRIVATE JUCE_MODAL_LOOPS_PERMITTED=1)
add_test(NAME core COMMAND DjingTests)
add_test(NAME ui_selftest COMMAND Djing --selftest "${CMAKE_BINARY_DIR}/selftest")
set_tests_properties(ui_selftest PROPERTIES TIMEOUT 120)
