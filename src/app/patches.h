// The patch packages the signed release lists: downloaded and checked into the launcher's packages folder.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

namespace patches {

struct Package {
    std::string id;
    long long version = 0;
    std::string sha256;
    long long size = 0;
    std::string url;
};

// Entries that are not sound (name, size, https url) are left out.
std::vector<Package> listed(const std::string& manifest);

std::filesystem::path packages_folder();  // %LOCALAPPDATA%\Resurvarium\packages

// An empty manifest keeps the packages already there; without `install` updates are only reported. A failure
// leaves the game without packages rather than blocking Play.
bool prepare(const std::string& signed_manifest, bool install, bool& update_available,
             std::vector<std::filesystem::path>& packages, std::string& problem, std::string& note);

}  // namespace patches
