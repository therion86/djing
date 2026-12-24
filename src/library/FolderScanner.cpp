#include "FolderScanner.h"
#include "audio/AudioDecoder.h"
#include <windows.h>

namespace dj
{
static std::int64_t join (DWORD high, DWORD low) { return ((std::int64_t) high << 32) | low; }

FileEntry FileEntry::of (const juce::File& f)
{
    FileEntry e;
    e.path = f.getFullPathName();
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (GetFileAttributesExW (e.path.toWideCharPointer(), GetFileExInfoStandard, &d) != 0)
    {
        e.size = join (d.nFileSizeHigh, d.nFileSizeLow);
        e.time = join (d.ftLastWriteTime.dwHighDateTime, d.ftLastWriteTime.dwLowDateTime);
    }
    return e;
}

bool FileEntry::sameAs (std::int64_t otherSize, std::int64_t otherTime) const noexcept
{
    // FAT speichert Ortszeit: Auf USB-Sticks verschiebt die Zeitumstellung alle Dateien um genau eine Stunde.
    constexpr std::int64_t hour = 36'000'000'000;
    const auto difference = std::abs (time - otherTime);
    return size == otherSize && (difference == 0 || difference == hour);
}

bool scanFolder (const juce::String& root, const std::atomic<bool>& stop, std::vector<FileEntry>& result)
{
    // Das Präfix hebt die Grenze von 260 Zeichen auf.
    const auto native = [] (const juce::String& p) { return std::wstring ((p.startsWith ("\\\\") ? "\\\\?\\UNC\\" + p.substring (2) : "\\\\?\\" + p).toWideCharPointer()); };

    std::vector<juce::String> open { root.trimCharactersAtEnd ("\\") };
    bool first = true;
    while (! open.empty())
    {
        if (stop.load())
            return false;
        const auto folder = open.back();
        open.pop_back();

        WIN32_FIND_DATAW d;
        const auto handle = FindFirstFileExW ((native (folder) + L"\\*").c_str(), FindExInfoBasic, &d, FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (handle == INVALID_HANDLE_VALUE)
        {
            if (first)
                return false;
            continue;
        }
        first = false;
        do
        {
            if ((d.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0 || d.cFileName[0] == L'.')
                continue;       // auch ".", ".." und die "._"-Dateien von macOS
            if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
            {
                // Verknüpfte Ordner könnten im Kreis führen.
                const bool link = (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0 && (d.dwReserved0 == IO_REPARSE_TAG_MOUNT_POINT || d.dwReserved0 == IO_REPARSE_TAG_SYMLINK);
                if (! link)
                    open.push_back (folder + "\\" + juce::String (d.cFileName));
                continue;
            }
            const juce::String name (d.cFileName);
            if (! AudioDecoder::isSupported (juce::File::createFileWithoutCheckingPath (name)))
                continue;
            constexpr DWORD recall = 0x00400000 | FILE_ATTRIBUTE_OFFLINE;      // FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS
            result.push_back ({ folder + "\\" + name, join (d.nFileSizeHigh, d.nFileSizeLow),
                                join (d.ftLastWriteTime.dwHighDateTime, d.ftLastWriteTime.dwLowDateTime), (d.dwFileAttributes & recall) != 0 });
        }
        while (FindNextFileW (handle, &d) != 0);
        FindClose (handle);
    }
    return true;
}
}
