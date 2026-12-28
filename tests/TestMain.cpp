#include <juce_events/juce_events.h>
#include "DeviceTest.h"
#include "audio/AudioDecoder.h"
#include <iostream>

bool writeNumberedVideo (const juce::File&, int frames, unsigned w, unsigned h, unsigned fps, unsigned rotation);

int runVideoLoadTool (const juce::StringArray&);
int runLeakTool (const juce::File&);
int runFormatTool (const juce::File&);
int runFixtureTool (const juce::File&);
int runNodeTool();
int runTagTool (const juce::File&);
int runSoundTool (const juce::StringArray&);
int runAlignTool (const juce::File& song, const juce::File& video);

struct ConsoleRunner : juce::UnitTestRunner
{
    void logMessage (const juce::String& m) override { std::cout << m << std::endl; }
};

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI init;
    if (argc > 2 && juce::String (argv[1]) == "--analyze")
        return runAnalyzeTool (juce::StringArray (argv + 2, argc - 2));
    if (const juce::StringArray args (argv + 1, argc - 1); args.contains ("--list-devices") || args.contains ("--device-test"))
        return runDeviceTool (args);

    if (argc == 7 && juce::String (argv[1]) == "--write-video")      // <Datei> <Breite> <Hoehe> <Bilder/s> <Sekunden>
    {
        const dj::MediaFoundationScope mf;
        const auto n = [argv] (int i) { return (unsigned) juce::String (argv[i]).getIntValue(); };
        return writeNumberedVideo (juce::File (juce::String::fromUTF8 (argv[2])), (int) (n (5) * n (6)), n (3), n (4), n (5), 0) ? 0 : 1;
    }
    if (argc == 6 && juce::String (argv[1]) == "--video-load")
        return runVideoLoadTool (juce::StringArray (argv + 1, argc - 1));
    if (argc == 3 && juce::String (argv[1]) == "--video-formats")   // <Ordner mit umgewandelten Testvideos>
        return runFormatTool (juce::File (juce::String::fromUTF8 (argv[2])));
    if (argc == 3 && juce::String (argv[1]) == "--leaks")            // <Ordner mit musik und videos>
        return runLeakTool (juce::File (juce::String::fromUTF8 (argv[2])));
    if (argc == 3 && juce::String (argv[1]) == "--fixtures")         // <Ordner mit GDTF- oder MA-Dateien>
        return runFixtureTool (juce::File (juce::String::fromUTF8 (argv[2])));
    if (argc == 3 && juce::String (argv[1]) == "--tags")             // <Ordner mit Musik>; schreibt nur in Kopien im Unterordner "geschrieben"
        return runTagTool (juce::File (juce::String::fromUTF8 (argv[2])));
    if (argc == 2 && juce::String (argv[1]) == "--nodes")            // sucht Art-Net-Geräte, verändert nichts
        return runNodeTool();
    if (argc == 3 && juce::String (argv[1]) == "--sound")          // <Textdatei mit einem Songpfad je Zeile>, nur lesend
        return runSoundTool (juce::StringArray::fromLines (juce::File (juce::String::fromUTF8 (argv[2])).loadFileAsString().trim()));
    if (argc == 4 && juce::String (argv[1]) == "--align")          // <Song> <Video>, nur lesend
        return runAlignTool (juce::File (juce::String::fromUTF8 (argv[2])), juce::File (juce::String::fromUTF8 (argv[3])));
    if (argc == 3 && juce::String (argv[1]) == "--library")
        return runLibraryTool (juce::String::fromUTF8 (argv[2]));
    if (const juce::StringArray args (argv + 1, argc - 1); args.contains ("--controllers"))
        return runControllerTool (args);

    ConsoleRunner runner;
    runner.setAssertOnFailure (false);
    // Auf Rechnern ohne Grafikkarte: alles außer den Tests, die Bilder rechnen oder in Echtzeit abspielen.
    const juce::StringArray needsGpu { "Titelanzeige", "Video-Engine", "ClipPlayer", "Video-Compositor", "Projektionsmapping: Bild" };
    if (argc == 2 && juce::String (argv[1]) == "--ohne-bild")
    {
        auto tests = juce::UnitTest::getAllTests();
        tests.removeIf ([&] (juce::UnitTest* t) { return needsGpu.contains (t->getName()); });
        runner.runTests (tests);
    }
    else runner.runAllTests();

    int passes = 0, failures = 0;
    for (int i = 0; i < runner.getNumResults(); ++i)
    {
        passes += runner.getResult (i)->passes;
        failures += runner.getResult (i)->failures;
    }
    std::cout << passes << " Pruefungen bestanden, " << failures << " fehlgeschlagen" << std::endl;
    return failures == 0 && passes > 0 ? 0 : 1;
}
