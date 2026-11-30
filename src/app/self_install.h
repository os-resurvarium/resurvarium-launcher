// The launcher installs itself for the current user: no administrator rights, no installer program.
#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "result.h"

namespace self_install {

constexpr wchar_t EXE_NAME[] = L"ResurvariumLauncher.exe";
constexpr wchar_t HANDED_OVER[] = L"--installed";      // the copy an install starts: it never installs again
constexpr wchar_t CLEAN_BELOW[] = L"--clean-below";    // ... and removes an older launcher's chain below this folder

// Tests use their own places. An empty place is one Windows did not give: nothing is ever made or removed there.
struct Places {
    std::filesystem::path program_folder;
    std::filesystem::path start_menu;
    std::filesystem::path desktop;
    std::wstring uninstall_key;  // under HKEY_CURRENT_USER
};

enum class Folder { programs, start_menu, desktop };

// Windows' folder for programs, the Start menu's programs or the Desktop, created when missing (%LOCALAPPDATA%\Programs
// does not exist on many PCs); empty when Windows gives none.
std::wstring known_folder(Folder folder);

// Built from `lookup`; a place it cannot resolve to an absolute path stays empty (never a relative path).
Places standard(const std::function<std::wstring(Folder)>& lookup = known_folder);

// An absolute path: the only kind of place the launcher writes to or removes from.
bool usable(const std::filesystem::path& place);

std::filesystem::path installed_exe(const Places& places);

bool is_installed(const Places& places, const std::filesystem::path& own_exe);

// Why this start must not install (it then runs where it was started), or empty: "handed_over" (it is the copy an
// install started), "no_place" (Windows gave no folder for programs), "below" (the folder lies inside the one it runs
// from). The first is the hard guard against any install loop, whatever the paths say.
std::string install_refusal(const Places& places, const std::filesystem::path& own_exe, bool handed_over);

// An installed launcher of a newer version stays. Refuses where install_refusal does; a shortcut whose folder Windows
// did not give is left out.
Result install(const Places& places, const std::filesystem::path& own_exe, const std::string& version);

// For a launcher that runs installed: the uninstall entry and the shortcuts are written again when they point
// elsewhere (into a chain an older launcher left). True when anything was rewritten.
bool repair_entries(const Places& places, const std::filesystem::path& own_exe, const std::string& version);

// The running exe cannot delete itself: it is named in `left` for remove_after_exit. Files are removed only from an
// absolute program folder that holds the launcher's exe.
Result uninstall(const Places& places, const std::filesystem::path& own_exe, std::vector<std::filesystem::path>& left);

// A hidden cmd.exe deletes `exe` and its empty folder once this process has ended.
void remove_after_exit(const std::filesystem::path& exe);

// The nested Resurvarium\Resurvarium\... folders launchers up to 1.3.0 left when Windows had no folder for programs:
// each level holds a copy of the launcher, perhaps Resurvarium.lnk and launcher part files, and the next level.
// chain_root: the folder above the chain that holds `start_folder` (start_folder itself when it is in none).
std::filesystem::path chain_root(const std::filesystem::path& start_folder);
// Removes the chain below `root`, deepest level first, long paths too: only when every level holds nothing else and
// `running_exe` is not inside it. A note for the log; empty when there is no chain.
std::string remove_chain(const std::filesystem::path& root, const std::filesystem::path& running_exe);

}  // namespace self_install
