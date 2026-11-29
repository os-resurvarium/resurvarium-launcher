#include "settings.h"

#include <windows.h>

#include <cerrno>
#include <cstdlib>
#include <cwctype>

#include "../../src/common.h"
#include "text.h"

namespace runtime {
namespace {

constexpr size_t MAX_VALUE = 2048;

std::wstring trim_folder(std::wstring folder) {
    while (!folder.empty() && (folder.back() == L'\\' || folder.back() == L'/')) {
        folder.pop_back();
    }
    return folder;
}

std::string trim(const std::string& value) {
    size_t first = value.find_first_not_of(" \t\r");
    size_t last = value.find_last_not_of(" \t\r");
    return first == std::string::npos ? std::string() : value.substr(first, last - first + 1);
}

bool read_number(const std::string& value, long long& out) {
    if (value.empty() || value.size() > 18) {
        return false;
    }
    char* end = nullptr;
    errno = 0;
    long long number = strtoll(value.c_str(), &end, 10);
    if (errno != 0 || *end != '\0' || number < 0) {
        return false;
    }
    out = number;
    return true;
}

}  // namespace

std::string Settings::option(const std::string& key) const {
    auto found = options.find(key);
    return found == options.end() ? std::string() : found->second;
}

std::wstring environment(const wchar_t* name) {
    wchar_t buffer[MAX_VALUE];
    DWORD length = GetEnvironmentVariableW(name, buffer, DWORD(MAX_VALUE));
    return (length && length < MAX_VALUE) ? std::wstring(buffer, length) : std::wstring();
}

Settings settings_from_environment() {
    Settings settings;
    settings.game_folder = text::lower(trim_folder(environment(ENV_GAME_DIR)));
    settings.mounts_file = environment(ENV_MOUNTS);
    settings.texts_file = environment(ENV_TEXTS);
    settings.log_file = environment(ENV_LOG);
    settings.self_test = environment(ENV_SELFTEST) == L"1";
    return settings;
}

Settings parse_settings(const std::string& text) {
    Settings settings;
    std::vector<std::string>& problems = settings.problems;
    size_t start = 0;
    int line_number = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        std::string line = trim(text.substr(start, end == std::string::npos ? std::string::npos : end - start));
        start = end == std::string::npos ? text.size() : end + 1;
        line_number++;
        if (line.empty() || line[0] == '#') {
            continue;
        }
        size_t equals = line.find('=');
        if (equals == std::string::npos) {
            problems.push_back("line " + std::to_string(line_number) + ": no '='");
            continue;
        }
        std::string key = trim(line.substr(0, equals));
        std::string value = trim(line.substr(equals + 1));
        if (value.size() >= MAX_VALUE) {
            problems.push_back("line " + std::to_string(line_number) + ": value too long");
            continue;
        }
        std::wstring wide = text::widen(value.c_str(), CP_UTF8);
        bool number_ok = true;
        if (key == "game") {
            settings.game_folder = text::lower(trim_folder(wide));
        } else if (key == "feature_off") {
            settings.features_off.push_back(value);
        } else if (key == "mount") {
            size_t bar = wide.find(L'|');
            std::wstring name = bar == std::wstring::npos ? L"" : wide.substr(0, bar);
            std::wstring path = bar == std::wstring::npos ? L"" : wide.substr(bar + 1);
            while (!name.empty() && name.back() == L' ') {
                name.pop_back();
            }
            while (!path.empty() && path.front() == L' ') {
                path.erase(path.begin());
            }
            // only resources.NN.db: a mount can never shadow another game file
            bool valid = name.size() == 15 && text::lower(name).rfind(L"resources.", 0) == 0 &&
                         iswdigit(name[10]) && iswdigit(name[11]) && text::lower(name.substr(12)) == L".db" &&
                         !path.empty();
            if (valid) {
                settings.mounts.emplace_back(name, path);
            } else {
                problems.push_back("line " + std::to_string(line_number) + ": mount needs resources.NN.db | path");
            }
        } else if (key == "texts") {
            settings.texts_file = wide;
        } else if (key == "log") {
            settings.log_file = wide;
        } else if (key == "self_test") {
            settings.self_test = value == "1";
        } else if (key == "server") {
            settings.server = wide;
        } else if (key == "localization") {
            settings.localization = wide;
        } else if (key == "profile") {
            settings.profile = wide;
        } else if (key == "launcher") {
            settings.launcher = wide;
        } else if (key == "checked") {
            number_ok = read_number(value, settings.checked);
        } else if (key == "stale_check") {
            settings.stale_check = value == "1";
        } else if (key == "stale_after_hours") {
            long long hours = 0;
            number_ok = read_number(value, hours) && hours <= 24 * 365;
            settings.stale_after_s = number_ok ? hours * 3600 : settings.stale_after_s;
        } else if (key == "release") {
            number_ok = read_number(value, settings.release);
        } else {
            settings.options[key] = value;
        }
        if (!number_ok) {
            problems.push_back("line " + std::to_string(line_number) + ": " + key + " needs a whole number");
        }
    }
    return settings;
}

}  // namespace runtime
