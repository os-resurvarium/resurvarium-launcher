// The runtime in the launcher's own game folder: the proxy DLL, the original it forwards to, runtime.cfg, the self-test.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include "result.h"
#include "update.h"

namespace runtime_files {

constexpr char PROXY[] = "game/binaries/x64/vostok_scaleform.dll";
constexpr char ORIGINAL[] = "game/binaries/x64/vostok_scaleform_orig.dll";
constexpr char CONFIG[] = "game/binaries/x64/runtime.cfg";
constexpr char TEST_CONFIG[] = "game/binaries/x64/runtime_selftest.cfg";
constexpr int FIRST_SLOT = 76;  // packages appear as resources.76.db and up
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
};

std::string text(const std::filesystem::path& folder, const Config& config);

// Without runtime.cfg the proxy leaves the game as shipped.
Result write(const std::filesystem::path& folder, const Config& config);
Result remove(const std::filesystem::path& folder);

// The proxy must be ours (`proxy_sha256`): only ours ends the process before the game's code runs.
Result self_test(const std::filesystem::path& folder, const Config& config, const std::string& proxy_sha256,
                 unsigned timeout_ms = 60000);

// The original DLL back under its own name, the proxy and runtime.cfg gone.
Result restore(const std::filesystem::path& folder);

}  // namespace runtime_files
