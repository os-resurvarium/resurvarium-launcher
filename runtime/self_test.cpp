#include "self_test.h"

#include <windows.h>

#include <cstring>
#include <string>
#include <vector>

#include "core/log.h"
#include "core/memory.h"
#include "core/text.h"
#include "feature.h"
#include "features/package_patches.h"
#include "vfs/mounts.h"

namespace runtime {
namespace {

// Without packages the game must be as shipped: the first package patch must not be there.
bool check_base_game() {
    const memory::Patch& first = features::package_patches::list()[0];
    bool untouched = memory::holds(first.address, first.expected.data(), first.expected.size());
    log::line("selftest: base game, no mods: signature check %s", untouched ? "untouched" : "PATCHED");
    return untouched;
}

bool check_package_patches() {
    bool passed = true;
    for (const memory::Patch& patch : features::package_patches::list()) {
        bool written = memory::holds(patch.address, patch.replacement.data(), patch.replacement.size());
        log::line("selftest: patch '%s' %s", patch.name, written ? "in place" : "MISSING");
        passed = passed && written;
    }
    return passed;
}

bool check_features(const std::vector<Installed>& installed) {
    bool passed = true;
    const std::vector<Feature>& list = registered_features();
    for (size_t index = 0; index < list.size(); index++) {
        Installed state = index < installed.size() ? installed[index] : Installed::failed;
        if (state == Installed::off) {
            continue;  // switched off by the release list: nothing of it is in the game to check
        }
        bool ok = state == Installed::yes && (!list[index].self_test || list[index].self_test());
        if (!ok) {
            log::line("selftest: feature '%s' FAILED", list[index].name);
        }
        passed = passed && ok;
    }
    log::line("selftest: %zu feature(s) checked", list.size());
    return passed;
}

// Through the redirected file functions, as the game will see the mounts.
bool check_mounts(const Settings& settings) {
    bool passed = true;
    std::wstring pattern = settings.game_folder + L"\\resources.*.db";
    WIN32_FIND_DATAW data;
    HANDLE search =
        mounts::find_first(pattern.c_str(), FindExInfoStandard, &data, FindExSearchNameMatch, nullptr, 0);
    int listed = 0;
    std::vector<std::wstring> seen;
    if (search != INVALID_HANDLE_VALUE) {
        do {
            listed++;
            seen.push_back(text::lower(data.cFileName));
        } while (mounts::find_next(search, &data));
        mounts::find_close(search);
    }
    log::line("selftest: listing shows %d archives", listed);
    for (const mounts::Mount& mount : mounts::all()) {
        bool in_list = false;
        for (const std::wstring& name : seen) {
            in_list = in_list || name == text::lower(mount.name);
        }
        HANDLE file = mounts::create_file_a(text::narrow(mount.virtual_path).c_str(), GENERIC_READ, FILE_SHARE_READ,
                                            nullptr, OPEN_EXISTING, 0, nullptr);
        char header[16] = {};
        DWORD got = 0;
        bool readable = file != INVALID_HANDLE_VALUE && ReadFile(file, header, 16, &got, nullptr) && got == 16;
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);
        }
        bool archive = readable && strncmp(header, "little-endian", 13) == 0;
        log::line("selftest: %s listed %s, opens %s, archive header %s", text::narrow(mount.name).c_str(),
                  in_list ? "yes" : "NO", readable ? "yes" : "NO", archive ? "yes" : "NO");
        passed = passed && in_list && readable && archive;
    }
    return passed;
}

}  // namespace

bool self_test(const Settings& settings, const std::vector<Installed>& installed) {
    bool packages = !mounts::all().empty();
    bool passed = packages ? check_package_patches() : check_base_game();
    passed = check_features(installed) && passed;
    if (packages) {
        passed = check_mounts(settings) && passed;
    }
    log::line("selftest: %s", passed ? "PASSED" : "FAILED");
    return passed;
}

}  // namespace runtime
