// The runtime in the launcher's own game folder: the proxy DLL, the original it forwards to, runtime.cfg, the self-test.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include "layout.h"
#include "result.h"
#include "update.h"

namespace runtime_files {

using layout::CONFIG;
using layout::ORIGINAL;
using layout::PROXY;
using layout::TEST_CONFIG;
constexpr int FIRST_SLOT = layout::LAST_ARCHIVE + 1;  // packages appear as resources.76.db and up
constexpr int LAST_SLOT = 99;

std::vector<update::Extra> extras(const std::string& proxy_bytes);

// Read by runtime/core/settings.h.
struct Config {
    long long release = 0;
    long long checked = 0;  // unix seconds
    std::filesystem::path launcher;
    std::string server;
    std::string localization;
    std::string profile = "Survarium-Steam";  // the user-data folder %LOCALAPPDATA%\<profile>
    std::vector<std::filesystem::path> packages;  // mounted in this order
    std::vector<std::string> features_off;        // runtime features the signed release switches off
    std::filesystem::path log;
    bool steam = false;      // Steam presence and achievements (runtime features/steam.cpp)
    std::string match_cost;  // launcher.json match_cost: the lobby's match cost by item (runtime features/match_cost.cpp)
};

// launcher.json's match_cost when it is only the table's characters and not too long, else "" (nothing is shown).
std::string checked_match_cost(const std::string& table);

std::string text(const std::filesystem::path& folder, const Config& config);

// Without runtime.cfg the proxy leaves the game as shipped.
Result write(const std::filesystem::path& folder, const Config& config);
Result remove(const std::filesystem::path& folder);

// The proxy must be ours (`proxy_sha256`): only ours ends the process before the game's code runs.
Result self_test(const std::filesystem::path& folder, const Config& config, const std::string& proxy_sha256,
                 unsigned timeout_ms = 60000);

// The folder's vostok_scaleform.dll is this launcher's proxy (`proxy_sha256`), not an older one or the game's.
bool proxy_current(const std::filesystem::path& folder, const std::string& proxy_sha256);

// The game starts from the folder: its exe, the proxy and the original DLL the proxy forwards to are there.
bool in_place(const std::filesystem::path& folder);

// The original DLL back under its own name, the proxy and runtime.cfg gone.
Result restore(const std::filesystem::path& folder);

}  // namespace runtime_files
