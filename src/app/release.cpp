#include "release.h"
#include <bcrypt.h>
#include <wincrypt.h>
#include <algorithm>
#include <fstream>
#include <vector>
#include "../common.h"
#include "../core.h"
#include "endpoints.h"
#include "json.h"
#include "net.h"

namespace fs = std::filesystem;

namespace release {

namespace {

constexpr long long MAX_LAUNCHER = 64LL << 20;
constexpr size_t MAX_SIGNED = 64 << 10;
constexpr long long MAX_FILE_LIST = 4LL << 20;
constexpr long long FORMAT = 2;  // the file list may hold "!" and "-" lines; 1 is still read

std::string from_base64(const std::string& text) {
    DWORD size = 0;
    if (!CryptStringToBinaryA(text.c_str(), (DWORD)text.size(), CRYPT_STRING_BASE64, nullptr, &size, nullptr, nullptr)) {
        return "";
    }
    std::string out(size, '\0');
    if (!CryptStringToBinaryA(text.c_str(), (DWORD)text.size(), CRYPT_STRING_BASE64, (BYTE*)out.data(), &size, nullptr,
                              nullptr)) {
        return "";
    }
    out.resize(size);
    return out;
}

std::string sha256_raw(const std::string& data) {
    std::string out(32, '\0');
    BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)data.data(), (ULONG)data.size(), (PUCHAR)out.data(), 32);
    return out;
}

bool plain_ascii(const std::string& text) {
    for (unsigned char letter : text) {
        if (letter < 0x20 || letter > 0x7e) {
            return false;
        }
    }
    return true;
}

bool hex64(const std::string& text) {
    if (text.size() != 64) {
        return false;
    }
    for (char letter : text) {
        if (!((letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'f'))) {
            return false;
        }
    }
    return true;
}

// `signature` is r || s.
bool signature_matches(const std::string& text, const std::string& signature, const PublicKey& key) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    if (BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_ECDSA_P256_ALGORITHM, nullptr, 0) != 0) {
        return false;
    }
    std::vector<unsigned char> blob(sizeof(BCRYPT_ECCKEY_BLOB) + key.size());
    auto* header = (BCRYPT_ECCKEY_BLOB*)blob.data();
    header->dwMagic = BCRYPT_ECDSA_PUBLIC_P256_MAGIC;
    header->cbKey = 32;
    memcpy(blob.data() + sizeof(BCRYPT_ECCKEY_BLOB), key.data(), key.size());
    BCRYPT_KEY_HANDLE handle = nullptr;
    bool matches = false;
    if (BCryptImportKeyPair(algorithm, nullptr, BCRYPT_ECCPUBLIC_BLOB, &handle, blob.data(), (ULONG)blob.size(), 0) ==
        0) {
        std::string hash = sha256_raw(text);
        matches = BCryptVerifySignature(handle, nullptr, (PUCHAR)hash.data(), 32, (PUCHAR)signature.data(), 64, 0) == 0;
        BCryptDestroyKey(handle);
    }
    BCryptCloseAlgorithmProvider(algorithm, 0);
    return matches;
}

Release refused(const std::string& why, const std::string& detail) {
    Release out;
    out.why = why;
    out.detail = detail;
    return out;
}

Release read_fields(const std::string& body) {
    Release out;
    out.body = body;
    out.sequence = json::int_field(body, "sequence", -1);
    out.launcher_version = json::string_field(body, "launcher_version");
    out.launcher_url = json::string_field(body, "launcher_url");
    out.launcher_size = json::int_field(body, "launcher_size", 0);
    out.launcher_sha256 = json::string_field(body, "launcher_sha256");
    out.exe_sha256 = json::string_field(body, "exe_sha256");
    out.files_url = json::string_field(body, "files_url");
    out.files_size = json::int_field(body, "files_size", 0);
    out.files_sha256 = json::string_field(body, "files_sha256");
    return out;
}

bool https(const std::string& url) {
    return url.rfind("https://", 0) == 0;
}

// Empty when every field is sound.
std::string bad_field(const Release& release) {
    if (release.sequence < 0) {
        return "sequence is missing or negative";
    }
    if (release.launcher_version.empty()) {
        return "launcher_version is missing";
    }
    if (!https(release.launcher_url)) {
        return "launcher_url is not an https:// address";
    }
    if (release.launcher_size <= 0 || release.launcher_size > MAX_LAUNCHER) {
        return "launcher_size " + std::to_string(release.launcher_size) + " is not between 1 byte and 64 MB";
    }
    if (!hex64(release.launcher_sha256) || !hex64(release.exe_sha256)) {
        return "launcher_sha256 or exe_sha256 is not 64 lowercase hex digits";
    }
    if (release.files_url.empty()) {
        return "";
    }
    if (!https(release.files_url) || release.files_size <= 0 || release.files_size > MAX_FILE_LIST ||
        !hex64(release.files_sha256)) {
        return "file list (files_url, files_size, files_sha256) is not an https:// address of at most 4 MB with "
               "its SHA-256";
    }
    return "";
}

fs::path own_exe() {
    wchar_t buffer[MAX_PATH * 4] = {};
    GetModuleFileNameW(nullptr, buffer, MAX_PATH * 4);
    return buffer;
}

}  // namespace

std::string expected_exe(const Release& found) {
    return found.valid && !found.exe_sha256.empty() ? found.exe_sha256 : std::string(KNOWN_EXE_SHA256);
}

bool older(const std::string& mine, const std::string& theirs) {
    size_t mine_at = 0;
    size_t theirs_at = 0;
    while (mine_at < mine.size() || theirs_at < theirs.size()) {
        long left = strtol(mine.c_str() + mine_at, nullptr, 10);
        long right = strtol(theirs.c_str() + theirs_at, nullptr, 10);
        if (left != right) {
            return left < right;
        }
        mine_at = mine.find('.', mine_at);
        theirs_at = theirs.find('.', theirs_at);
        mine_at = mine_at == std::string::npos ? mine.size() : mine_at + 1;
        theirs_at = theirs_at == std::string::npos ? theirs.size() : theirs_at + 1;
    }
    return false;
}

std::vector<PublicKey> parse_keys(const std::string& text) {
    std::vector<PublicKey> keys;
    size_t start = 0;
    while (start < text.size()) {
        size_t comma = text.find(',', start);
        std::string digits = text.substr(start, comma == std::string::npos ? std::string::npos : comma - start);
        PublicKey key{};
        if (digits.size() != key.size() * 2 || digits.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) {
            return {};
        }
        for (size_t index = 0; index < key.size(); index++) {
            key[index] = static_cast<unsigned char>(std::stoul(digits.substr(index * 2, 2), nullptr, 16));
        }
        keys.push_back(key);
        start = comma == std::string::npos ? text.size() : comma + 1;
    }
    return keys;
}

const std::vector<PublicKey>& embedded_keys() {
    static const std::vector<PublicKey> keys = parse_keys(RELEASE_KEYS);
    return keys;
}

Release verify(const std::string& launcher_json, long long newest_seen) {
    return verify_with_keys(launcher_json, newest_seen, embedded_keys());
}

Release verify_with_keys(const std::string& launcher_json, long long newest_seen, const std::vector<PublicKey>& keys) {
    if (keys.empty()) {
        return refused("no_key", "this build has no release key (LAUNCHER_RELEASE_KEYS), so it accepts no release");
    }
    std::string body = json::string_field(launcher_json, "signed");
    std::string signature_text = json::string_field(launcher_json, "signature");
    if (body.empty() || signature_text.empty()) {
        return refused("unsigned", "launcher.json carries no signed release (\"signed\" or \"signature\" is empty)");
    }
    std::string signature = from_base64(signature_text);
    if (signature.size() != 64) {
        return refused("malformed_signature", "the signature is " + std::to_string(signature.size()) +
                                                  " bytes after base64, not the 64 of r || s");
    }
    if (body.size() > MAX_SIGNED || !plain_ascii(body)) {
        return refused("malformed", "the signed text is not printable ASCII of at most 64 KB");
    }
    bool matched = std::any_of(keys.begin(), keys.end(), [&](const PublicKey& key) {
        return signature_matches(body, signature, key);
    });
    if (!matched) {
        return refused("signature_mismatch", "the signature matches the signed text with none of this build's keys "
                                             "(signed with another key, or changed after signing)");
    }
    long long format = json::int_field(body, "format", 0);
    if (format != 1 && format != FORMAT) {
        return refused("format", "format " + std::to_string(format) + " is unknown to this launcher (it reads 1 and " +
                                     std::to_string(FORMAT) + "): a newer launcher is needed");
    }
    Release out = read_fields(body);
    std::string bad = bad_field(out);
    if (!bad.empty()) {
        return refused("malformed", "the signed text's " + bad);
    }
    if (out.sequence < newest_seen) {
        return refused("rollback", "sequence " + std::to_string(out.sequence) + " is older than " +
                                       std::to_string(newest_seen) + ", the newest this PC accepted");
    }
    out.valid = true;
    return out;
}

std::vector<std::string> features_off(const std::string& signed_body, const std::string& launcher_version) {
    std::vector<std::string> names;
    for (const std::string& row : json::objects(json::nested_field(signed_body, "features_off"))) {
        std::string name = json::string_field(row, "name");
        std::string first = json::string_field(row, "from");
        std::string last = json::string_field(row, "to");
        bool plain = !name.empty() && name.size() <= 40 &&
                     name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos;
        bool before = !first.empty() && older(launcher_version, first);
        bool after = !last.empty() && older(last, launcher_version);
        if (plain && !before && !after) {
            names.push_back(name);
        }
    }
    return names;
}

bool install_launcher(const Release& release, std::string& error, bool start) {
    if (!release.valid) {
        error = "no signed release";
        return false;
    }
    std::string rest = release.launcher_url.substr(8);
    size_t slash = rest.find('/');
    if (slash == std::string::npos || slash == 0) {
        error = "bad address " + release.launcher_url;
        return false;
    }
    int status = 0;
    std::string bytes = net::download(core::widen(rest.substr(0, slash)), core::widen(rest.substr(slash)),
                                      (size_t)release.launcher_size, status);
    if (status != 200 || (long long)bytes.size() != release.launcher_size) {
        error = "download failed (HTTP " + std::to_string(status) + ", " + std::to_string(bytes.size()) + " of " +
                std::to_string(release.launcher_size) + " bytes)";
        return false;
    }
    if (core::sha256_hex(bytes) != release.launcher_sha256) {
        error = "the download does not match the signed SHA-256";
        return false;
    }
    fs::path exe = own_exe();
    fs::path fresh = exe;
    fresh += L".new";
    fs::path old = exe;
    old += L".old";
    std::ofstream(fresh, std::ios::binary | std::ios::trunc).write(bytes.data(), (std::streamsize)bytes.size());
    if (core::sha256_hex(core::read_file(fresh)) != release.launcher_sha256) {  // a full disk or a scanner
        DeleteFileW(fresh.c_str());
        error = "cannot write " + core::narrow(fresh.wstring()) + " (no rights in this folder, or an antivirus)";
        return false;
    }
    // a running exe can be renamed, not overwritten
    DeleteFileW(old.c_str());
    if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(fresh.c_str());
        error = "cannot rename the running launcher (Windows error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (!MoveFileExW(fresh.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DWORD code = GetLastError();
        MoveFileExW(old.c_str(), exe.c_str(), MOVEFILE_REPLACE_EXISTING);
        DeleteFileW(fresh.c_str());
        error = "cannot put the new launcher in place (Windows error " + std::to_string(code) + ")";
        return false;
    }
    if (!start) {
        return true;
    }
    std::wstring command = L"\"" + exe.wstring() + L"\" --updated " + std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, exe.parent_path().c_str(),
                        &startup, &process)) {
        error = "the new launcher is installed but did not start (Windows error " + std::to_string(GetLastError()) +
                "): start it again";
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

void after_update(const std::wstring& command_line) {
    size_t at = command_line.find(L"--updated ");
    if (at == std::wstring::npos) {
        DeleteFileW((own_exe().wstring() + L".old").c_str());
        return;
    }
    DWORD old_id = (DWORD)wcstoul(command_line.c_str() + at + 10, nullptr, 10);
    HANDLE old_process = old_id ? OpenProcess(SYNCHRONIZE, FALSE, old_id) : nullptr;
    if (old_process) {
        WaitForSingleObject(old_process, 15000);
        CloseHandle(old_process);
    }
    fs::path old = own_exe();
    old += L".old";
    for (int attempt = 0; attempt < 10 && fs::exists(old) && !DeleteFileW(old.c_str()); attempt++) {
        Sleep(300);
    }
}

}  // namespace release
