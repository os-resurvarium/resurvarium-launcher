// The launcher's verifier on a launcher.json file, for tests/test_release_roundtrip.py (release.py signs, this reads):
//   release_check <launcher.json> <newest seen sequence> [<public keys, 128 hex digits each, comma-separated>]
//                 (no keys: the build's own)
//   release_check --embedded-key   (the build's keys, comma-separated, or "none")
// Prints "valid ..." and the packages the launcher would install (exit 0), or "refused <why>: <detail>" (exit 1).
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../src/app/patches.h"
#include "../../src/app/release.h"
#include "../../src/core.h"

namespace {

std::string hex(const release::PublicKey& key) {
    std::string out;
    char pair[3] = {};
    for (unsigned char byte : key) {
        std::snprintf(pair, sizeof(pair), "%02x", byte);
        out += pair;
    }
    return out;
}

int report(const release::Release& found) {
    if (!found.valid) {
        std::printf("refused %s: %s\n", found.why.c_str(), found.detail.c_str());
        return 1;
    }
    std::printf("valid sequence %lld launcher %s exe %s\n", found.sequence, found.launcher_version.c_str(),
                found.exe_sha256.c_str());
    for (const patches::Package& package : patches::listed(found.body)) {
        std::printf("package %s %lld %lld %s %s\n", package.id.c_str(), package.version, package.size,
                    package.sha256.c_str(), package.url.c_str());
    }
    return 0;
}

}  // namespace

int main(int count, char** arguments) {
    if (count == 2 && std::string(arguments[1]) == "--embedded-key") {
        std::string keys;
        for (const release::PublicKey& key : release::embedded_keys()) {
            keys += (keys.empty() ? "" : ",") + hex(key);
        }
        std::printf("%s\n", keys.empty() ? "none" : keys.c_str());
        return 0;
    }
    if (count != 3 && count != 4) {
        std::fprintf(stderr, "release_check <launcher.json> <newest seen sequence> [<public keys hex,...>]\n");
        return 2;
    }
    std::string manifest = core::read_file(core::widen(arguments[1]));
    long long newest_seen = std::atoll(arguments[2]);
    if (count == 3) {
        return report(release::verify(manifest, newest_seen));
    }
    std::vector<release::PublicKey> keys = release::parse_keys(arguments[3]);
    if (keys.empty()) {
        std::fprintf(stderr, "public keys are 128 hex digits each, separated by commas\n");
        return 2;
    }
    return report(release::verify_with_keys(manifest, newest_seen, keys));
}
