#include "patches.h"

#include <windows.h>

#include <algorithm>
#include <fstream>

#include "../core.h"
#include "json.h"
#include "net.h"
#include "settings.h"

namespace fs = std::filesystem;

namespace patches {

namespace {

constexpr long long MAX_PACKAGE = 256ll << 20;

std::string file_name(const Package& package) {
    return package.id + "-" + std::to_string(package.version) + ".db";
}

// The same rule as the server's manifest check.
bool plain_name(const std::string& text) {
    return !text.empty() && text.size() <= 40 &&
           std::all_of(text.begin(), text.end(), [](char letter) {
               return (letter >= 'a' && letter <= 'z') || (letter >= '0' && letter <= '9') || letter == '-';
           });
}

bool download(const Package& package, const fs::path& target, std::string& note) {
    std::string rest = package.url.substr(8);
    size_t slash = rest.find('/');
    int status = 0;
    std::string body = net::download(core::widen(rest.substr(0, slash)), core::widen(rest.substr(slash)),
                                     (size_t)package.size, status);
    if (status != 200 || (long long)body.size() != package.size || core::sha256_hex(body) != package.sha256) {
        note = "package " + package.id + ": download failed (HTTP " + std::to_string(status) + ", " +
               std::to_string(body.size()) + " of " + std::to_string(package.size) + " bytes" +
               (status == 200 && (long long)body.size() == package.size ? ", wrong SHA-256" : "") + ")";
        return false;
    }
    fs::path part = target;
    part += L".part";
    std::ofstream(part, std::ios::binary).write(body.data(), (std::streamsize)body.size());
    std::error_code error;
    fs::rename(part, target, error);
    if (error) {
        note = "package " + package.id + ": cannot save it in the packages folder (" + error.message() + ")";
    }
    return !error;
}

std::vector<fs::path> present() {
    std::vector<fs::path> files;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(packages_folder(), error)) {
        if (entry.is_regular_file() && entry.path().extension() == L".db") {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    return files;
}

}  // namespace

// The entries are flat objects, so each runs from one '{' to the next '}'.
std::vector<Package> listed(const std::string& manifest) {
    std::vector<Package> packages;
    size_t at = json::value_at(manifest, "packages");
    if (at == std::string::npos || manifest[at] != '[') {
        return packages;
    }
    size_t end = manifest.find(']', at);
    for (size_t open = manifest.find('{', at); open < end; open = manifest.find('{', open + 1)) {
        size_t close = manifest.find('}', open);
        if (close == std::string::npos || close > end) {
            break;
        }
        std::string entry = manifest.substr(open, close - open + 1);
        Package package{json::string_field(entry, "id"), json::int_field(entry, "version", -1),
                        json::string_field(entry, "sha256"), json::int_field(entry, "size", 0),
                        json::string_field(entry, "url")};
        bool sound = plain_name(package.id) && package.version >= 0 && package.sha256.size() == 64 && package.size > 0 &&
                     package.size <= MAX_PACKAGE && package.url.rfind("https://", 0) == 0 &&
                     package.url.find("/patches/") != std::string::npos;
        if (sound) {
            packages.push_back(package);
        }
    }
    return packages;
}

fs::path packages_folder() {
    return settings::data_folder() / L"packages";
}

bool prepare(const std::string& signed_manifest, bool install, bool& update_available, std::vector<fs::path>& packages,
             std::string& problem, std::string& note) {
    std::error_code error;
    fs::create_directories(packages_folder(), error);
    update_available = false;
    if (!signed_manifest.empty()) {
        std::vector<Package> listed_packages = listed(signed_manifest);
        std::vector<std::wstring> wanted;
        for (const Package& package : listed_packages) {
            fs::path target = packages_folder() / core::widen(file_name(package));
            wanted.push_back(target.filename().wstring());
            bool have = fs::exists(target, error) && core::sha256_hex(core::read_file(target)) == package.sha256;
            if (have) {
                continue;
            }
            if (!install) {
                update_available = true;  // the packages in place stay in use until the player updates
                continue;
            }
            if (!download(package, target, note)) {
                problem = note.find("cannot save") != std::string::npos ? "save" : "download";
                return false;
            }
        }
        bool stale = false;
        for (const fs::path& file : present()) {
            if (std::find(wanted.begin(), wanted.end(), file.filename().wstring()) == wanted.end()) {
                stale = true;
                if (install) {
                    fs::remove(file, error);
                }
            }
        }
        update_available = update_available || (stale && !install);
    }
    packages = present();
    if (packages.empty()) {
        problem = "no_packages";
        note = signed_manifest.empty() ? "no patch packages yet and no verified release from the server"
                                       : "no patch packages installed yet";
        return false;
    }
    return true;
}

}  // namespace patches
