#include "game.h"
#include <tlhelp32.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include "../core.h"
#include "disk.h"

namespace fs = std::filesystem;

namespace game {

namespace {

std::wstring environment(const wchar_t* name) {
    wchar_t buffer[MAX_PATH * 2] = {};
    GetEnvironmentVariableW(name, buffer, MAX_PATH * 2);
    return buffer;
}

// The game's settings, shared by every start of the Steam profile (the launcher's and a start script's).
fs::path user_cfg() {
    return fs::path(environment(L"LOCALAPPDATA")) / L"Survarium-Steam" / L"user.cfg";
}

// user.cfg's lines are "<key> <value>"; `line` may end in its line break.
bool has_key(const std::string& line, const std::string& key) {
    size_t length = key.size();
    return line.compare(0, length, key) == 0 && line.size() > length && (line[length] == ' ' || line[length] == '\t');
}

std::string ending_of(const std::string& line) {
    return line.find("\r\n") != std::string::npos ? "\r\n" : "\n";
}

std::string value_of(const std::string& line, const std::string& key) {
    size_t start = line.find_first_not_of(" \t", key.size());
    size_t end = line.find_last_not_of(" \t\r\n");
    return start == std::string::npos || end < start ? std::string() : line.substr(start, end - start + 1);
}

std::string folded(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char letter) {
        return static_cast<char>(std::tolower(letter));
    });
    return text;
}

// One printable word with an @: anything else could add lines to the game's settings.
bool plain_address(const std::string& email) {
    bool printable = std::all_of(email.begin(), email.end(), [](unsigned char letter) {
        return letter > 0x20 && letter < 0x7f;
    });
    return printable && !email.empty() && email.size() <= 254 && email.find('@') != std::string::npos;
}

// The file's own lines, each with its line break.
std::vector<std::string> lines_of(const std::string& text) {
    std::vector<std::string> lines;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        end = end == std::string::npos ? text.size() : end + 1;
        lines.push_back(text.substr(start, end - start));
        start = end;
    }
    return lines;
}

// With `logging_rule debug` in user.cfg the game logs ~135 unbuffered lines a second and loses frames.
void debug_logging_off() {
    fs::path file = user_cfg();
    std::error_code error;
    if (!fs::exists(file, error)) {
        return;
    }
    std::string text = core::read_file(file);
    std::string out;
    bool found = false;
    for (std::string line : lines_of(text)) {
        if (has_key(line, "logging_rule")) {
            line = "logging_rule  info" + ending_of(line);
            found = true;
        }
        out += line;
    }
    if (!found) {
        out += (out.empty() || out.back() == '\n' ? "" : "\r\n") + std::string("logging_rule  info\r\n");
    }
    if (out != text) {
        disk::write_whole(file, out);
    }
}

std::wstring registry_string(HKEY root, const wchar_t* key, const wchar_t* value) {
    wchar_t buffer[MAX_PATH * 2] = {};
    DWORD size = sizeof(buffer);
    if (RegGetValueW(root, key, value, RRF_RT_REG_SZ, nullptr, buffer, &size) != ERROR_SUCCESS) {
        return L"";
    }
    return buffer;
}

// Steam's library folders: Steam itself and every "path" in steamapps\libraryfolders.vdf.
std::vector<fs::path> steam_libraries() {
    std::vector<fs::path> libraries;
    std::wstring steam = registry_string(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath");
    if (steam.empty()) {
        return libraries;
    }
    fs::path steam_path = fs::path(steam).make_preferred();
    libraries.push_back(steam_path);
    std::string vdf = core::read_file(steam_path / L"steamapps" / L"libraryfolders.vdf");
    size_t at = 0;
    while ((at = vdf.find("\"path\"", at)) != std::string::npos) {
        size_t open = vdf.find('"', at + 6);
        size_t close = open == std::string::npos ? open : vdf.find('"', open + 1);
        if (close == std::string::npos) {
            break;
        }
        std::string path = vdf.substr(open + 1, close - open - 1);
        for (size_t slash = path.find("\\\\"); slash != std::string::npos; slash = path.find("\\\\", slash + 1)) {
            path.erase(slash, 1);  // the file escapes backslashes
        }
        libraries.push_back(fs::u8path(path));
        at = close + 1;
    }
    return libraries;
}

bool same_file(const fs::path& left, const fs::path& right) {
    std::error_code ignored;
    return fs::equivalent(left, right, ignored);
}

std::string now_stamp() {
    std::time_t now = std::time(nullptr);
    std::tm local = {};
    localtime_s(&local, &now);
    char text[32] = {};
    std::strftime(text, sizeof(text), "%Y%m%d_%H%M%S", &local);
    return text;
}

void copy_matching(const fs::path& folder, const std::vector<std::wstring>& extensions, const fs::path& target) {
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(folder, error)) {
        std::wstring extension = entry.path().extension().wstring();
        std::transform(extension.begin(), extension.end(), extension.begin(), ::towlower);
        if (entry.is_regular_file() && std::find(extensions.begin(), extensions.end(), extension) != extensions.end()) {
            CopyFileW(entry.path().c_str(), (target / entry.path().filename()).c_str(), FALSE);  // a locked one is skipped
        }
    }
}

}  // namespace

std::string for_support(const std::string& user_cfg_text) {
    std::string out;
    for (const std::string& line : lines_of(user_cfg_text)) {
        bool personal = line.rfind("account_", 0) == 0 || line.rfind("sn_account_", 0) == 0 ||
                        line.rfind("app_ticket", 0) == 0;
        out += personal ? "" : line;
    }
    return out;
}

std::string with_login(const std::string& user_cfg_text, const std::string& email) {
    std::vector<std::string> lines = lines_of(user_cfg_text);
    bool same = std::any_of(lines.begin(), lines.end(), [&](const std::string& line) {
        return has_key(line, "account_name") && folded(value_of(line, "account_name")) == folded(email);
    });
    if (same || !plain_address(email)) {
        return user_cfg_text;
    }
    std::string ending = user_cfg_text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    std::string out;
    bool named = false;
    for (const std::string& line : lines) {
        if (has_key(line, "account_digest")) {
            continue;  // the remember token belongs to the old account
        }
        if (has_key(line, "account_name")) {
            out += "account_name " + email + ending_of(line);
            named = true;
        } else {
            out += line;
        }
    }
    return named ? out : "account_name " + email + ending + out;
}

std::string remember_login(const std::string& email) {
    fs::path file = user_cfg();
    std::error_code error;
    if (!fs::exists(file, error)) {
        return "";  // the game writes its own settings at its first start
    }
    std::string text = core::read_file(file);
    std::string out = with_login(text, email);
    if (out == text) {
        return "";
    }
    Result written = disk::write_whole(file, out);
    return written.ok ? "the game's remembered login is now the launcher's account (the game asks its password once)"
                      : "the game's remembered login could not be changed: " + written.detail;
}

bool has_game(const fs::path& folder) {
    std::error_code ignored;
    return !folder.empty() && fs::exists(exe_of(folder), ignored);
}

fs::path exe_of(const fs::path& folder) {
    return folder / L"game" / L"binaries" / L"x64" / L"survarium.exe";
}

fs::path find(const std::string& configured) {
    if (!configured.empty() && has_game(fs::u8path(configured))) {
        return fs::u8path(configured);
    }
    for (const fs::path& library : steam_libraries()) {
        fs::path candidate = library / L"steamapps" / L"common" / L"Survarium";
        if (has_game(candidate)) {
            return candidate;
        }
    }
    return {};
}

bool build_ok(const fs::path& folder, const std::string& expected_sha256) {
    return core::sha256_hex(core::read_file(exe_of(folder))) == expected_sha256;
}

std::vector<DWORD> running(const fs::path& folder) {
    std::vector<DWORD> found;
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return found;
    }
    fs::path exe = exe_of(folder);
    PROCESSENTRY32W entry{sizeof(entry)};
    for (BOOL more = Process32FirstW(snapshot, &entry); more; more = Process32NextW(snapshot, &entry)) {
        if (_wcsicmp(entry.szExeFile, L"survarium.exe") != 0) {
            continue;
        }
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry.th32ProcessID);
        if (!process) {
            continue;
        }
        wchar_t image[MAX_PATH * 2] = {};
        DWORD size = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(process, 0, image, &size) && same_file(image, exe)) {
            found.push_back(entry.th32ProcessID);  // this folder's game, not another program of that name
        }
        CloseHandle(process);
    }
    CloseHandle(snapshot);
    return found;
}

void close(const std::vector<DWORD>& process_ids) {
    for (DWORD process_id : process_ids) {
        HANDLE process = OpenProcess(PROCESS_TERMINATE | SYNCHRONIZE, FALSE, process_id);
        if (process) {
            TerminateProcess(process, 1);
            WaitForSingleObject(process, 5000);
            CloseHandle(process);
        }
    }
}

HANDLE start(const fs::path& folder, const std::string& server, const std::string& voice, const fs::path& game_log,
             std::string& error) {
    std::string language = voice == "auto" || voice.empty() ? core::language_of(folder / L"launcher.cfg") : voice;
    debug_logging_off();
    return start_logged(exe_of(folder), server, language, game_log, error);
}

fs::path warnings_of(const fs::path& game_log) {
    return game_log.parent_path() / L"game_warnings.txt";
}

HANDLE start_logged(const fs::path& exe, const std::string& server, const std::string& language,
                    const fs::path& game_log, std::string& error) {
    // The game opens a visible console unless its parent has one: a CREATE_NO_WINDOW cmd gives it a hidden one.
    // cmd runs the game itself and waits for it ("start" would give the game no standard handles: its log, which it
    // writes to stdout unbuffered, line by line, would never reach the file). With /s cmd takes the text between
    // the outer quotes as it is.
    std::wstring system = environment(L"SystemRoot") + L"\\System32\\cmd.exe";
    std::wstring command = L"\"" + system + L"\" /d /s /c \"\"" + exe.wstring() +
                           L"\" -product_name=Survarium-Steam -server=" + core::widen(server) + L" -localization=" +
                           core::widen(language) +
                           L" -bugtrap_crash_marker -console -log_to_stdout -log_verbosity=info\"";
    // stderr gets a file of its own: its writers (the voice library's and libpng's warnings, unbuffered, in pieces)
    // would otherwise cut into the game's lines, and the launcher reads those lines after the game
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE log = CreateFileW(game_log.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS,
                             FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE warnings = CreateFileW(warnings_of(game_log).c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = log;
    startup.hStdError = warnings;
    PROCESS_INFORMATION process{};
    // the game gets Windows' own error mode back: the launcher keeps loader error boxes away from its self-tests
    BOOL started = CreateProcessW(system.c_str(), command.data(), nullptr, nullptr, TRUE,
                                  CREATE_NO_WINDOW | CREATE_DEFAULT_ERROR_MODE, nullptr, exe.parent_path().c_str(),
                                  &startup, &process);
    for (HANDLE file : {log, warnings}) {
        if (file != INVALID_HANDLE_VALUE) {
            CloseHandle(file);  // the game holds its own copy
        }
    }
    if (!started) {
        error = "cannot start the game (Windows error " + std::to_string(GetLastError()) + ")";
        return nullptr;
    }
    CloseHandle(process.hThread);
    return process.hProcess;
}

fs::path save_logs(const fs::path& game_log, const fs::path& logs_folder) {
    std::string stamp = now_stamp();
    fs::path work = logs_folder / core::widen("survarium_logs_" + stamp);
    fs::path zip = logs_folder / core::widen("survarium_logs_" + stamp + ".zip");
    std::error_code error;
    fs::create_directories(work, error);
    CopyFileW(game_log.c_str(), (work / L"game_log.txt").c_str(), FALSE);
    CopyFileW(warnings_of(game_log).c_str(), (work / L"game_warnings.txt").c_str(), FALSE);
    for (const wchar_t* name : {L"hook.log", L"launcher.log", L"connection.txt", L"selftest_game_log.txt"}) {
        CopyFileW((logs_folder.parent_path() / L"session" / name).c_str(), (work / name).c_str(), FALSE);
    }
    copy_matching(fs::path(environment(L"LOCALAPPDATA")) / L"Survarium-Steam", {L".journal", L".log", L".cfg"}, work);
    if (fs::exists(work / L"user.cfg", error)) {
        disk::write_whole(work / L"user.cfg", for_support(core::read_file(work / L"user.cfg")));
    }
    auto fresh = fs::file_time_type::clock::now() - std::chrono::hours(12);
    for (const auto& entry : fs::directory_iterator(environment(L"TEMP"), error)) {
        std::wstring name = entry.path().filename().wstring();
        if (name.rfind(L"Survarium-Steam_error_report_", 0) == 0 && entry.last_write_time(error) > fresh) {
            CopyFileW(entry.path().c_str(), (work / entry.path().filename()).c_str(), FALSE);
        }
    }
    // Windows' own tar (since Windows 10 1803) writes the zip: no library of ours
    std::wstring tar = environment(L"SystemRoot") + L"\\System32\\tar.exe";
    std::wstring command = L"\"" + tar + L"\" -a -c -f \"" + zip.wstring() + L"\" -C \"" + work.wstring() + L"\" .";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (CreateProcessW(tar.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
                       &startup, &process)) {
        WaitForSingleObject(process.hProcess, 120000);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    fs::remove_all(work, error);
    std::vector<fs::path> zips;
    for (const auto& entry : fs::directory_iterator(logs_folder, error)) {
        if (entry.path().extension() == L".zip") {
            zips.push_back(entry.path());
        }
    }
    std::sort(zips.begin(), zips.end());
    for (size_t index = 0; index + 5 < zips.size(); index++) {
        fs::remove(zips[index], error);  // the newest 5 stay (the names sort by time)
    }
    return fs::exists(zip, error) ? zip : fs::path();
}

}  // namespace game
