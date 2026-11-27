// The launcher's own game folder; its record names every file put there, so an uninstall removes exactly those.
#pragma once
#include <filesystem>
#include <set>
#include <string>
#include <vector>

#include "file_list.h"
#include "result.h"

namespace owned {

constexpr wchar_t RECORD[] = L"resurvarium_install.txt";  // at the folder's top; its presence makes the folder ours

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

// For when no signed list is at hand. launcher.cfg is `keep`: the player's game may change it.
std::vector<file_list::Entry> walk(const std::filesystem::path& source);

// Files the launcher did not make stay and are named in `kept`.
Result remove_files(const std::filesystem::path& folder, std::vector<std::string>& kept);

}  // namespace owned
