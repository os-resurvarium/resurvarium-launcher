#include "settings.h"
#include <windows.h>
#include <dpapi.h>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include "../core.h"
#include "disk.h"
#include "entries.h"

namespace settings {

namespace {

std::string trim(const std::string& text) {
    size_t start = text.find_first_not_of(" \t\r\n");
    size_t end = text.find_last_not_of(" \t\r\n");
    return start == std::string::npos ? std::string() : text.substr(start, end - start + 1);
}

std::filesystem::path file() {
    return data_folder() / L"launcher.cfg";
}

// "email\ntoken" encrypted for this Windows user (DPAPI), as hex
std::string protect(const std::string& email, const std::string& token) {
    if (token.empty()) {
        return "";
    }
    std::string plain = email + "\n" + token;
    DATA_BLOB in{(DWORD)plain.size(), (BYTE*)plain.data()};
    DATA_BLOB out{};
    if (!CryptProtectData(&in, L"Resurvarium", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return "";
    }
    std::string hex;
    char pair[3] = {};
    for (DWORD index = 0; index < out.cbData; index++) {
        snprintf(pair, sizeof(pair), "%02x", out.pbData[index]);
        hex += pair;
    }
    LocalFree(out.pbData);
    return hex;
}

void unprotect(const std::string& hex, Settings& values) {
    std::string blob;
    for (size_t index = 0; index + 1 < hex.size(); index += 2) {
        blob += (char)strtol(hex.substr(index, 2).c_str(), nullptr, 16);
    }
    DATA_BLOB in{(DWORD)blob.size(), (BYTE*)blob.data()};
    DATA_BLOB out{};
    if (blob.empty() || !CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        return;  // another user's or a damaged file: signed out
    }
    std::string plain((const char*)out.pbData, out.cbData);
    LocalFree(out.pbData);
    size_t newline = plain.find('\n');
    if (newline != std::string::npos) {
        values.email = plain.substr(0, newline);
        values.token = plain.substr(newline + 1);
    }
}

bool host_name(const std::string& host) {
    return !host.empty() && host.size() <= 253 &&
           host.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-") == std::string::npos;
}

}  // namespace

bool valid_voice(const std::string& voice) {
    return voice == "auto" || core::known_language(voice);
}

bool valid_server(const std::string& server) {
    size_t colon = server.rfind(':');
    std::string port = colon == std::string::npos ? "" : server.substr(colon + 1);
    bool port_ok = !port.empty() && port.size() <= 5 && port.find_first_not_of("0123456789") == std::string::npos &&
                   std::stol(port) > 0 && std::stol(port) <= 65535;
    return port_ok && host_name(server.substr(0, colon));
}

bool valid_site(const std::string& site) {
    return host_name(site);
}

std::filesystem::path data_folder() {
    wchar_t buffer[MAX_PATH * 2] = {};
    GetEnvironmentVariableW(L"LOCALAPPDATA", buffer, MAX_PATH * 2);
    std::filesystem::path folder = std::filesystem::path(buffer) / L"Resurvarium";
    std::error_code ignored;
    std::filesystem::create_directories(folder, ignored);
    return folder;
}

Settings load() {
    Settings values;
    std::ifstream in(file());
    std::string line;
    bool defaults_in_file = false;  // launchers before 1.2.1 saved the build's defaults
    while (std::getline(in, line)) {
        size_t equals = line.find('=');
        if (equals == std::string::npos || trim(line).rfind('#', 0) == 0) {
            continue;
        }
        std::string key = trim(line.substr(0, equals));
        std::string value = trim(line.substr(equals + 1));
        if (key == "game_path") {
            values.game_path = value;
        } else if (key == "install_path") {
            values.install_path = value;
        } else if (key == "move_to") {
            values.move_to = value;
        } else if (key == "move_from") {
            values.move_from = value;
        } else if (key == "installed_release") {
            values.installed_release = strtoll(value.c_str(), nullptr, 10);
        } else if (key == "voice") {
            values.voice = valid_voice(value) ? value : "auto";
        } else if (key == "hide") {
            values.hide = value != "0";
        } else if (key == "steam") {
            values.steam = value == "1";
        } else if (key == "visual_patch") {
            values.visual_patch = value == "1";
        } else if (key == "ui_lang") {
            values.ui_lang = value;
        } else if (key == "server" && valid_server(value)) {
            values.server = value;
            defaults_in_file = defaults_in_file || value == DEFAULT_SERVER;
        } else if (key == "site" && valid_site(value)) {
            values.site = value;
            defaults_in_file = defaults_in_file || value == DEFAULT_SITE;
        } else if (key == "entry") {
            values.entry = entries::valid_name(value) ? value : "auto";
        } else if (key == "reach_probe") {
            values.reach_probe = value == "1";
        } else if (key == "lobby_trouble") {
            values.lobby_trouble = value;
        } else if (key == "checked") {
            values.checked = strtoll(value.c_str(), nullptr, 10);
        } else if (key == "release_sequence") {
            values.release_sequence = strtoll(value.c_str(), nullptr, 10);
        } else if (key == "account") {
            unprotect(value, values);
        }
    }
    in.close();
    if (defaults_in_file) {
        save(values);  // the defaults leave the file, so a later build's defaults take effect
    }
    return values;
}

Result save(const Settings& values) {
    std::ostringstream out;
    out << "# Resurvarium Launcher settings (the launcher writes this file)\n";
    out << "game_path = " << values.game_path << "\n";
    out << "install_path = " << values.install_path << "\n";
    out << "move_to = " << values.move_to << "\n";
    out << "move_from = " << values.move_from << "\n";
    out << "installed_release = " << values.installed_release << "\n";
    out << "voice = " << values.voice << "\n";
    out << "hide = " << (values.hide ? "1" : "0") << "\n";
    out << "steam = " << (values.steam ? "1" : "0") << "\n";
    out << "visual_patch = " << (values.visual_patch ? "1" : "0") << "\n";
    out << "ui_lang = " << values.ui_lang << "\n";
    // a value equal to the build's default is left out, also when an older launcher.cfg still holds it
    if (values.server != DEFAULT_SERVER) {
        out << "server = " << values.server << "\n";
    }
    if (values.site != DEFAULT_SITE) {
        out << "site = " << values.site << "\n";
    }
    out << "entry = " << values.entry << "\n";
    out << "reach_probe = " << (values.reach_probe ? "1" : "0") << "\n";
    out << "lobby_trouble = " << values.lobby_trouble << "\n";
    out << "checked = " << values.checked << "\n";
    out << "release_sequence = " << values.release_sequence << "\n";
    out << "account = " << protect(values.email, values.token) << "\n";
    // it holds the rollback anchor and the token: a crash leaves the old file or the new one, never half of one
    return disk::write_whole(file(), out.str());
}

}  // namespace settings
