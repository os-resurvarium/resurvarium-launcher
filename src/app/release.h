// Signed releases (docs/release.md): the launcher installs only what the release key signed.
#pragma once
#include <windows.h>
#include <array>
#include <filesystem>
#include <string>
#include <vector>

namespace release {

// X || Y of the P-256 point.
using PublicKey = std::array<unsigned char, 64>;

struct Release {
    bool valid = false;
    // no_key unsigned malformed_signature signature_mismatch format malformed rollback
    std::string why;
    std::string detail;
    std::string body;
    long long sequence = 0;
    std::string launcher_version;
    std::string launcher_url;
    long long launcher_size = 0;
    std::string launcher_sha256;
    std::string exe_sha256;
    std::string files_url;  // empty: no file list, only the exe is checked
    long long files_size = 0;
    std::string files_sha256;
    bool kept = false;  // read from this PC's copy of the last accepted release (kept.h): the server gave none now
};

// The game build Play expects: the verified release's exe, else the build's own known 0.69d exe (never a value from
// an unsigned answer: a hostile answer would put fresh installs into "wrong build").
std::string expected_exe(const Release& found);

// Number by number: older("1.2.9", "1.2.10") is true.
bool older(const std::string& mine, const std::string& theirs);

// `newest_seen` is the highest sequence this PC accepted.
Release verify(const std::string& launcher_json, long long newest_seen);

// Any one of `keys` may have signed it; tests sign with test keys.
Release verify_with_keys(const std::string& launcher_json, long long newest_seen, const std::vector<PublicKey>& keys);

// The runtime features the release switches off for this launcher version: the names of its "features_off" rows
// whose optional "from" and "to" versions (both inclusive) hold `launcher_version`.
std::vector<std::string> features_off(const std::string& signed_body, const std::string& launcher_version);

// The release keys' public halves as 128 hex digits each, separated by commas; empty when one is not.
std::vector<PublicKey> parse_keys(const std::string& text);

// LAUNCHER_RELEASE_KEYS: the working key and the offline backup key; empty in a build without them.
const std::vector<PublicKey>& embedded_keys();

// The running exe becomes <exe>.old; on failure nothing changed.
bool install_launcher(const Release& release, std::string& error, bool start = true);

// --updated <pid>: waits for the old launcher to end, then removes <exe>.old.
void after_update(const std::wstring& command_line);

}  // namespace release
