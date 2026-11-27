// The launcher installs itself for the current user: no administrator rights, no installer program.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include "result.h"

namespace self_install {

constexpr wchar_t EXE_NAME[] = L"ResurvariumLauncher.exe";

// Tests use their own places.
struct Places {
    std::filesystem::path program_folder;
    std::filesystem::path start_menu;
    std::filesystem::path desktop;
    std::wstring uninstall_key;  // under HKEY_CURRENT_USER
};

Places standard();

std::filesystem::path installed_exe(const Places& places);

bool is_installed(const Places& places, const std::filesystem::path& own_exe);

// An installed launcher of a newer version stays.
Result install(const Places& places, const std::filesystem::path& own_exe, const std::string& version);

// The running exe cannot delete itself: it is named in `left` for remove_after_exit.
Result uninstall(const Places& places, const std::filesystem::path& own_exe, std::vector<std::filesystem::path>& left);

// A hidden cmd.exe deletes `exe` and its empty folder once this process has ended.
void remove_after_exit(const std::filesystem::path& exe);

}  // namespace self_install
