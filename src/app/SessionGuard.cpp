#include "SessionGuard.h"
#include <windows.h>
#include <dbghelp.h>
#include <csignal>
#include <exception>

namespace dj
{
namespace
{
// Alles vorab angelegt: Im Absturz selbst darf nichts mehr Speicher anfordern.
wchar_t dumpFolder[MAX_PATH * 2], dumpFile[MAX_PATH * 2 + 64], logFile[MAX_PATH * 2];
decltype (&MiniDumpWriteDump) writeDump = nullptr;
std::atomic<bool> handled { false };

LONG WINAPI onCrash (EXCEPTION_POINTERS* e)
{
    if (handled.exchange (true))
        return EXCEPTION_EXECUTE_HANDLER;
    SYSTEMTIME t;
    GetLocalTime (&t);
    CreateDirectoryW (dumpFolder, nullptr);
    wsprintfW (dumpFile, L"%s\\Djing-%04d%02d%02d-%02d%02d%02d.dmp", dumpFolder, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    if (const auto f = CreateFileW (dumpFile, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); f != INVALID_HANDLE_VALUE)
    {
        MINIDUMP_EXCEPTION_INFORMATION info { GetCurrentThreadId(), e, FALSE };
        if (writeDump != nullptr)
            writeDump (GetCurrentProcess(), GetCurrentProcessId(), f, (MINIDUMP_TYPE) (MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules), &info, nullptr, nullptr);
        CloseHandle (f);
    }
    if (const auto f = CreateFileW (logFile, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr); f != INVALID_HANDLE_VALUE)
    {
        char line[160];
        const auto offset = (std::uintptr_t) e->ExceptionRecord->ExceptionAddress - (std::uintptr_t) GetModuleHandleW (nullptr);
        const int n = wsprintfA (line, "ABSTURZ %02d:%02d:%02d  Code %08lX  Djing+%08lX%08lX\r\n", t.wHour, t.wMinute, t.wSecond, e->ExceptionRecord->ExceptionCode, (unsigned long) ((std::uint64_t) offset >> 32), (unsigned long) offset);
        DWORD written = 0;
        WriteFile (f, line, (DWORD) n, &written, nullptr);
        CloseHandle (f);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

[[noreturn]] void raiseCrash (DWORD code)
{
    // Über eine echte Ausnahme, damit der Speicherabzug den Stapel dieses Threads enthält.
    RaiseException (code, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    std::_Exit (3);
}
}

void SessionGuard::installCrashHandler (const juce::File& dir)
{
    const auto folder = dir.getChildFile ("crash");
    folder.getFullPathName().copyToUTF16 (reinterpret_cast<juce::CharPointer_UTF16::CharType*> (dumpFolder), sizeof (dumpFolder));
    dir.getChildFile ("djing.log").getFullPathName().copyToUTF16 (reinterpret_cast<juce::CharPointer_UTF16::CharType*> (logFile), sizeof (logFile));
    if (const auto m = LoadLibraryExW (L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
        writeDump = reinterpret_cast<decltype (writeDump)> (reinterpret_cast<void*> (GetProcAddress (m, "MiniDumpWriteDump")));
    SetUnhandledExceptionFilter (onCrash);
    std::set_terminate ([] { raiseCrash (0xE0000001); });
    std::signal (SIGABRT, [] (int) { raiseCrash (0xE0000002); });
    _set_abort_behavior (0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);

    // Nur die letzten fünf Abbilder behalten.
    auto dumps = folder.findChildFiles (juce::File::findFiles, false, "Djing-*.dmp");
    dumps.sort();
    for (int i = 0; i < dumps.size() - 5; ++i)
        dumps[i].deleteFile();
}

//==============================================================================
SessionGuard::SessionGuard (AppContext& a, const juce::File& dir) : app (a), file (dir.getChildFile ("sitzung.json"))
{
    interrupted = file.existsAsFile();
    if (interrupted)
        if (const auto root = juce::JSON::parse (file); const auto* list = root["decks"].getArray())
            for (int d = 0; d < juce::jmin (list->size(), AudioEngine::numDecks); ++d)
                if (const auto path = (*list)[d]["file"].toString(); juce::File::isAbsolutePath (path))
                    restoring[(size_t) d] = { juce::File (path), juce::jmax (0.0, (double) (*list)[d]["seconds"]) };
    save();
    startTimer (250);
}

SessionGuard::~SessionGuard()
{
    stopTimer();
    if (awake) SetThreadExecutionState (ES_CONTINUOUS);
    file.deleteFile();
}

bool SessionGuard::isPlaying (AudioEngine& e)
{
    for (int d = 0; d < AudioEngine::numDecks; ++d)
        if (std::abs (e.deck (d).getPosition().framesPerSecond) > 1.0)
            return true;
    return false;
}

bool SessionGuard::restoreDecks()
{
    bool any = false;
    for (int d = 0; d < AudioEngine::numDecks; ++d)
        if (auto& deck = restoring[(size_t) d]; deck.file.existsAsFile())
        {
            app.loader.load (d, deck.file);
            any = true;
        }
        else deck = {};
    return any;
}

void SessionGuard::timerCallback()
{
    for (int d = 0; d < AudioEngine::numDecks; ++d)
    {
        auto& wanted = restoring[(size_t) d];
        if (wanted.file == juce::File()) continue;
        // Sobald der Track spielbar ist und niemand ihn schon benutzt, an die alte Stelle.
        if (const auto t = app.loader.getTrack (d); t != nullptr && ! app.loader.isLoading (d))
        {
            if (t->file == wanted.file && std::abs (app.engine.deck (d).getPosition().framesPerSecond) < 1.0)
                app.engine.deck (d).seek (wanted.seconds * t->sampleRate);
            wanted = {};
        }
        else if (t == nullptr && ! app.loader.isLoading (d) && ticks > 40)
            wanted = {};
    }

    const bool playing = isPlaying (app.engine);
    if (playing != awake)
    {
        SetThreadExecutionState (playing ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED : ES_CONTINUOUS);
        awake = playing;
    }
    if (++ticks % 8 == 0)
        save();
}

void SessionGuard::save()
{
    auto now = decks;
    for (int d = 0; d < AudioEngine::numDecks; ++d)
    {
        auto& deck = now[(size_t) d];
        const auto t = app.loader.getTrack (d);
        if (restoring[(size_t) d].file != juce::File()) deck = restoring[(size_t) d];
        else if (t == nullptr)                          deck = {};
        else                                            deck = { t->file, app.engine.deck (d).getPosition().frame / t->sampleRate };
    }
    if (now == decks && ticks > 0)
        return;
    decks = now;
    juce::Array<juce::var> list;
    for (auto& deck : decks)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("file", deck.file.getFullPathName());
        o->setProperty ("seconds", deck.seconds);
        list.add (o);
    }
    auto* root = new juce::DynamicObject();
    root->setProperty ("decks", list);
    const auto temp = file.getSiblingFile ("sitzung.tmp");
    if (temp.replaceWithText (juce::JSON::toString (juce::var (root), true)))
        temp.moveFileTo (file);
}
}
