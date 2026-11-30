// The launcher's own game folder; its record names every file put there, so an uninstall removes exactly those.
#pragma once
#include <windows.h>

#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "file_list.h"
#include "result.h"

namespace owned {

constexpr wchar_t RECORD[] = L"resurvarium_install.txt";  // at the folder's top; its presence makes the folder ours
constexpr wchar_t LOCK[] = L"resurvarium_lock.txt";        // open while a launcher works on the folder

// Held while a launcher checks, updates or removes the folder, so a second one (another Windows user or session,
// which the single-instance mutex does not see) never undoes a swap under the first. The file goes with the handle.
class Lock {
public:
    Lock() = default;
    ~Lock();
    Lock(const Lock&) = delete;
    Lock& operator=(const Lock&) = delete;
    // "busy" when another launcher holds it; a folder without the record is not ours and has nothing to hold
    Result take(const std::filesystem::path& folder);
    bool held() const;
    void release();

private:
    HANDLE handle = INVALID_HANDLE_VALUE;
};

struct Record {
    std::filesystem::path source;     // never written
    std::set<std::string> files;      // relative paths, '/' between folders
};

// <source's drive>\Resurvarium\Survarium, so hard links need no extra space.
std::filesystem::path default_folder(const std::filesystem::path& source);

bool read(const std::filesystem::path& folder, Record& record);
Result write(const std::filesystem::path& folder, const Record& record);

// Refuses a folder with other files, and one inside the source or holding it: Steam's folder is never written.
Result claim(const std::filesystem::path& folder, const std::filesystem::path& source, Record& record);

// Whether a path (relative, '/' between folders) is one of the game's own files: on the exact list of the final
// install's files (known_files.h, generated from a clean install), letter case aside, and not the launcher's own.
// Nothing else is the game's: a DXVK d3d11.dll or another program's file beside survarium.exe never is.
bool game_path(const std::string& relative);

// The final install's size of a game file, -1 for any other path.
long long known_size(const std::string& relative);

// Whether a path is one of the launcher's own files (layout.h): the runtime, its settings, the record, the lock, the
// swap journal and the files a write or swap leaves for a moment. They may stay in the launcher's folder although
// no list names them, and are never taken from a source.
bool launcher_path(const std::string& relative);

// The game's own files in `source`, for when no signed list is at hand: the known files it holds, each under its
// listed name and taken as it is (a changed one too: it is the player's game). Nothing else in the folder is read,
// linked, copied or recorded. launcher.cfg is `keep`: the player's game may change it.
std::vector<file_list::Entry> walk(const std::filesystem::path& source);

// Files the launcher did not make stay and are named in `kept`.
Result remove_files(const std::filesystem::path& folder, std::vector<std::string>& kept);

}  // namespace owned
