// The launcher's verifier on a launcher.json file, for tests/test_release_roundtrip.py (release.py signs, this reads):
//   release_check <launcher.json> <newest seen sequence> [<public keys, 128 hex digits each, comma-separated>]
//                 (no keys: the build's own)
//   release_check --embedded-key   (the build's keys, comma-separated, or "none")
//   release_check --classify <relative path>...   (one line per path: "<game 0|1> <launcher 0|1> <path>")
// Prints "valid ..." and the packages the launcher would install (exit 0), or "refused <why>: <detail>" (exit 1).
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../src/app/entries.h"
#include "../../src/app/owned.h"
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
    for (const entries::Entry& entry : entries::listed(found.body)) {
        std::string match;
        for (int port : entry.match) {
            match += (match.empty() ? "" : ",") + std::to_string(port);
        }
        std::printf("entry %s %s %d %d %s\n", entry.name.c_str(), entry.host.c_str(), entry.login, entry.lobby,
                    match.c_str());
    }
    if (!entries::listed(found.body).empty()) {
        entries::Policy policy = entries::policy(found.body);
        std::printf("check %d %d %d %d %d\n", policy.timeout_ms, policy.pings, policy.large_pings, policy.large_bytes,
                    policy.valid_minutes);
    }
    char version[32] = {};
    size_t length = 0;
    getenv_s(&length, version, sizeof(version), "RELEASE_CHECK_LAUNCHER");  // the version the switches are read for
    for (const std::string& name : release::features_off(found.body, length ? version : "1.0.0")) {
        std::printf("feature_off %s\n", name.c_str());
    }
    return 0;
}

}  // namespace

int main(int count, char** arguments) {
    if (count >= 2 && std::string(arguments[1]) == "--classify") {
        for (int index = 2; index < count; index++) {
            std::printf("%d %d %s\n", owned::game_path(arguments[index]) ? 1 : 0,
                        owned::launcher_path(arguments[index]) ? 1 : 0, arguments[index]);
        }
        return 0;
    }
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
