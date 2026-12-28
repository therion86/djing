#include "AppContext.h"
#include "SelfTest.h"
#include "SessionGuard.h"
#include "StressTest.h"
#include "ui/MainWindow.h"

namespace dj
{
/** Optionen: --data-dir <Ordner>, --track-a <Datei>, --track-b <Datei> (ebenso c und d), --selftest <Ausgabeordner>,
    --crash-test (stürzt nach 6 s absichtlich ab, nur mit --data-dir),
    --stress <Ordner> <Minuten> [Monitor] (nur mit --data-dir) */
class Application : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    bool moreThanOneInstanceAllowed() override          { return getCommandLineParameters().contains ("--selftest") || getCommandLineParameters().contains ("--data-dir"); }

    void initialise (const juce::String&) override
    {
        const juce::ArgumentList args ("Djing", getCommandLineParameterArray());
        const auto option = [&args] (const char* name)
        {
            const int i = args.indexOfOption (name);
            return i >= 0 && i + 1 < args.size() ? args[i + 1].resolveAsFile() : juce::File();
        };
        const auto selfTestDir = option ("--selftest");

        auto dataDir = option ("--data-dir");
        if (selfTestDir != juce::File())
        {
            // Der Test darf die echten Einstellungen nie berühren.
            dataDir = selfTestDir.getChildFile ("data");
            dataDir.deleteRecursively();
        }
        else if (dataDir == juce::File())
        {
            dataDir = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Djing");
        }

        logger.reset (new juce::FileLogger (dataDir.getChildFile ("djing.log"), "Djing " + getApplicationVersion(), 256 * 1024));
        juce::Logger::setCurrentLogger (logger.get());
        if (selfTestDir == juce::File())
            SessionGuard::installCrashHandler (dataDir);

        try { context = std::make_unique<AppContext> (dataDir); }
        catch (const std::exception& e)
        {
            juce::Logger::writeToLog (e.what());
            juce::NativeMessageBox::showMessageBoxAsync (juce::MessageBoxIconType::WarningIcon, "Djing",
                T8 ("Die Musikbibliothek konnte nicht geöffnet werden:\n") + dataDir.getFullPathName() + "\n\n" + e.what(), nullptr,
                juce::ModalCallbackFunction::create ([] (int) { quit(); }));
            return;
        }
        juce::LookAndFeel::setDefaultLookAndFeel (&context->theme);

        for (auto* name : { "--track-a", "--track-b", "--track-c", "--track-d" })
            if (const auto f = option (name); f.existsAsFile())
                context->startTracks.add (f);

        if (selfTestDir != juce::File())
        {
            setApplicationReturnValue (runUiSelfTest (*context, selfTestDir) == 0 ? 0 : 1);
            quit();
            return;
        }

        if (context->settings.getLoadWarning().isNotEmpty())
            juce::Logger::writeToLog (context->settings.getLoadWarning());
        session = std::make_unique<SessionGuard> (*context, dataDir);
        window = std::make_unique<MainWindow> (context->registry, context->settings, context->audio);
        const auto show = [this] (const juce::String& m)
        {
            juce::Logger::writeToLog (m);
            if (window != nullptr)
                window->showMessage (m);
        };
        context->loader.onMessage = show;
        context->devices.onMessage = show;
        context->library.onMessage = show;
        context->nowPlaying.onMessage = show;
        context->video.onMessage = show;
        context->light.onMessage = show;
        if (context->library.getWarning().isNotEmpty())
            show (context->library.getWarning());
        if (context->light.getLoadWarning().isNotEmpty())
            show (context->light.getLoadWarning());
        context->devices.openSaved();
        for (int i = 0; i < context->startTracks.size(); ++i)
            context->loader.load (i, context->startTracks[i]);
        if (session->wasInterrupted())
        {
            context->library.continueSession();
            // Etwas später, damit Meldungen beim Start den Hinweis nicht verdecken.
            const auto text = context->startTracks.isEmpty() && session->restoreDecks() ? T8 ("Djing wurde unerwartet beendet. Die Tracks liegen wieder an der alten Stelle, PLAY startet sie.")
                                                                         : T8 ("Djing wurde beim letzten Mal unerwartet beendet.");
            juce::Timer::callAfterDelay (3000, [this, text] { if (window != nullptr) window->showMessage (text); });
            juce::Logger::writeToLog (text);
        }
        context->controllers.onMessage = show;
        context->controllers.start();
        context->library.startBackgroundWork();
        juce::Logger::writeToLog ("Gestartet");
        if (args.containsOption ("--crash-test") && option ("--data-dir") != juce::File())
            juce::Timer::callAfterDelay (6000, [] { juce::Thread::launch ([] { *reinterpret_cast<volatile int*> (8) = 1; }); });
        if (const int i = args.indexOfOption ("--stress"); i >= 0 && i + 2 < args.size() && option ("--data-dir") != juce::File())
            stress = std::make_unique<StressTest> (*context, args[i + 1].resolveAsFile(), args[i + 2].text.getDoubleValue(), i + 3 < args.size() && ! args[i + 3].isOption() ? args[i + 3].text : juce::String(), true,
                                                   [this] (bool ok) { setApplicationReturnValue (ok ? 0 : 1); juce::MessageManager::callAsync ([] { quit(); }); });
    }

    void shutdown() override
    {
        if (context != nullptr)
            context->loader.onMessage = context->devices.onMessage = context->library.onMessage = context->nowPlaying.onMessage = context->video.onMessage = context->light.onMessage = context->controllers.onMessage = nullptr;
        stress.reset();
        confirm.reset();
        session.reset();
        window.reset();
        if (context != nullptr)
        {
            context->registry.dispatchChanges();
            if (const auto r = context->settings.save(); r.failed())
                juce::Logger::writeToLog (r.getErrorMessage());
        }
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        context.reset();
        juce::Logger::writeToLog ("Beendet");
        juce::Logger::setCurrentLogger (nullptr);
    }

    void systemRequestedQuit() override
    {
        // Ein versehentlicher Klick auf das X darf keine laufende Musik beenden.
        if (window == nullptr || ! SessionGuard::isPlaying (context->engine))
            return quit();
        if (confirm != nullptr)
            return confirm->toFront (true);
        confirm = std::make_unique<juce::AlertWindow> (T8 ("Die Musik läuft noch"), T8 ("Djing wirklich beenden? Der Ton stoppt sofort."), juce::MessageBoxIconType::WarningIcon, window.get());
        confirm->addButton ("Weiterspielen", 0, juce::KeyPress (juce::KeyPress::escapeKey), juce::KeyPress (juce::KeyPress::returnKey));
        confirm->addButton ("Beenden", 1);
        confirm->enterModalState (true, juce::ModalCallbackFunction::create ([this] (int result)
        {
            juce::MessageManager::callAsync ([this, result] { confirm.reset(); if (result == 1) quit(); });
        }), false);
    }
    void anotherInstanceStarted (const juce::String&) override { if (window != nullptr) window->toFront (true); }

private:
    std::unique_ptr<juce::FileLogger> logger;
    std::unique_ptr<AppContext> context;
    std::unique_ptr<StressTest> stress;
    std::unique_ptr<SessionGuard> session;
    std::unique_ptr<MainWindow> window;
    std::unique_ptr<juce::AlertWindow> confirm;
};
}

START_JUCE_APPLICATION (dj::Application)
