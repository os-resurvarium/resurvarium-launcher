// What the next start runs with: runtime and packages, the runtime alone, or the plain game; a failure falls back.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include "runtime_files.h"

namespace prepare {

struct Outcome {
    bool runtime = false;
    bool packages = false;
    std::string problem;
    std::string note;
};

// Without a passing self-test runtime.cfg is removed, so a direct start runs the game as shipped.
Outcome runtime(const std::filesystem::path& folder, runtime_files::Config& config,
                const std::vector<std::filesystem::path>& packages, const std::string& proxy_sha256,
                const std::filesystem::path& proof);

}  // namespace prepare
