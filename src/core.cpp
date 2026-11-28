#include "core.h"
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <sstream>

namespace core {

std::wstring widen(const std::string& text) {
    int size = MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0);
    std::wstring out(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), size);
    return out;
}

std::string narrow(const std::wstring& text) {
    int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), size, nullptr, nullptr);
    return out;
}

std::filesystem::path own_folder() {
    wchar_t buffer[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, buffer, MAX_PATH * 4);
    return std::filesystem::path(buffer).parent_path();
}

std::string read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream content;
    content << file.rdbuf();
    return content.str();
}

std::string sha256_hex(const std::string& data) {
    unsigned char digest[32] = {};
    // a failure gives "", which no file ever hashes to
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, (PUCHAR)data.data(), (ULONG)data.size(), digest,
                   sizeof(digest)) != 0) {
        return "";
    }
    char hex[65] = {};
    for (int index = 0; index < 32; index++) {
        sprintf_s(hex + index * 2, 3, "%02x", digest[index]);
    }
    return hex;
}

namespace {

// the original launcher's language numbers 0..9
const char* const LANGUAGES[] = {"english", "russian", "ukrainian", "german", "polish",
                                 "french",  "spanish", "chinese",   "portuguese", "turkish"};

}  // namespace

bool known_language(const std::string& name) {
    return std::find(std::begin(LANGUAGES), std::end(LANGUAGES), name) != std::end(LANGUAGES);
}

std::string language_of(const std::filesystem::path& launcher_cfg) {
    std::string raw = read_file(launcher_cfg);
    std::string text;
    if (raw.size() >= 2 && (unsigned char)raw[0] == 0xFF && (unsigned char)raw[1] == 0xFE) {
        for (size_t index = 2; index + 1 < raw.size(); index += 2) {
            text.push_back(raw[index]);  // UTF-16LE, the keys are ASCII
        }
    } else {
        text = raw;
    }
    size_t key = text.find("language");
    if (key == std::string::npos) {
        return "english";
    }
    size_t digit = text.find_first_of("0123456789", key);
    int index = digit == std::string::npos ? 0 : atoi(text.c_str() + digit);
    return (index >= 0 && index < 10) ? LANGUAGES[index] : "english";
}

}  // namespace core
