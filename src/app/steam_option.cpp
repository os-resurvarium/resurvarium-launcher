// Steam's launch option for Survarium (steam_option.h).
#include "steam_option.h"

#include <windows.h>
#include <tlhelp32.h>

#include <algorithm>
#include <fstream>
#include <sstream>
#include <vector>

#include "../core.h"
#include "game.h"

namespace fs = std::filesystem;

namespace steam_option {

namespace {

constexpr char APPS_PATH[] = "userlocalconfigstore/software/valve/steam/apps";
constexpr char APP_ID[] = "355840";
constexpr DWORD SHUTDOWN_WAIT_MS = 60000;

// A quoted string (`text` unescaped) or a brace ('{', '}'), with its place in the file.
struct Token {
    char kind;
    size_t begin;
    size_t end;
    std::string text;
};

std::vector<Token> tokenize(const std::string& vdf) {
    std::vector<Token> tokens;
    size_t at = 0;
    while (at < vdf.size()) {
        char next = vdf[at];
        if (isspace((unsigned char)next)) {
            at++;
        } else if (vdf.compare(at, 2, "//") == 0) {
            at = vdf.find('\n', at);
            at = at == std::string::npos ? vdf.size() : at;
        } else if (next == '{' || next == '}') {
            tokens.push_back({next, at, at + 1, ""});
            at++;
        } else if (next == '"') {
            Token token{'"', at, 0, ""};
            for (at++; at < vdf.size() && vdf[at] != '"'; at++) {
                if (vdf[at] == '\\' && at + 1 < vdf.size()) {
                    char escaped = vdf[++at];
                    token.text += escaped == 'n' ? '\n' : escaped == 't' ? '\t' : escaped;
                } else {
                    token.text += vdf[at];
                }
            }
            token.end = ++at;
            tokens.push_back(token);
        } else {
            Token token{'"', at, 0, ""};  // an unquoted word
            while (at < vdf.size() && !isspace((unsigned char)vdf[at]) && vdf[at] != '{' && vdf[at] != '}') {
                token.text += vdf[at++];
            }
            token.end = at;
            tokens.push_back(token);
        }
    }
    return tokens;
}

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return (char)tolower(c); });
    return text;
}

std::string quoted(const std::string& text) {
    std::string out = "\"";
    for (char c : text) {
        out += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
    }
    return out + "\"";
}

// The places that matter: the apps block, the app's block in it, and the app's LaunchOptions key and value.
struct Places {
    int apps_close = -1;
    int app_close = -1;
    int option_key = -1;  // the value is the token after it
};

Places find_places(const std::vector<Token>& tokens) {
    Places places;
    std::vector<std::string> path;
    for (int index = 0; index < (int)tokens.size(); index++) {
        const Token& token = tokens[index];
        bool opens = token.kind == '"' && index + 1 < (int)tokens.size() && tokens[index + 1].kind == '{';
        std::string joined;
        for (const std::string& name : path) {
            joined += (joined.empty() ? "" : "/") + name;
        }
        if (opens) {
            path.push_back(lower(token.text));
            index++;
        } else if (token.kind == '}' && !path.empty()) {
            if (joined == APPS_PATH) {
                places.apps_close = index;
            } else if (joined == std::string(APPS_PATH) + "/" + APP_ID) {
                places.app_close = index;
            }
            path.pop_back();
        } else if (token.kind == '"' && joined == std::string(APPS_PATH) + "/" + APP_ID &&
                   lower(token.text) == "launchoptions" && index + 1 < (int)tokens.size() &&
                   tokens[index + 1].kind == '"') {
            places.option_key = index;
            index++;
        } else if (token.kind == '"' && index + 1 < (int)tokens.size() && tokens[index + 1].kind == '"') {
            index++;  // another key and its value
        }
    }
    return places;
}

size_t line_start(const std::string& text, size_t at) {
    size_t newline = text.rfind('\n', at);
    return newline == std::string::npos ? 0 : newline + 1;
}

// Inserts `lines` (each ending in a newline) before the brace at `brace`, one tab deeper than the brace.
std::string insert_before(const std::string& vdf, size_t brace, const std::vector<std::string>& lines) {
    size_t start = line_start(vdf, brace);
    std::string indent = vdf.substr(start, brace - start) + "\t";
    std::string block;
    for (const std::string& line : lines) {
        block += indent + line + "\n";
    }
    return vdf.substr(0, start) + block + vdf.substr(start);
}

std::wstring registry_text(const wchar_t* key, const wchar_t* value) {
    wchar_t buffer[MAX_PATH * 2] = {};
    DWORD size = sizeof(buffer);
    return RegGetValueW(HKEY_CURRENT_USER, key, value, RRF_RT_REG_SZ, nullptr, buffer, &size) == ERROR_SUCCESS ? buffer
                                                                                                                : L"";
}

DWORD registry_number(const wchar_t* key, const wchar_t* value) {
    DWORD number = 0;
    DWORD size = sizeof(number);
    RegGetValueW(HKEY_CURRENT_USER, key, value, RRF_RT_REG_DWORD, nullptr, &number, &size);
    return number;
}

DWORD steam_process_id() {
    DWORD pid = 0;
    DWORD size = sizeof(pid);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam\\ActiveProcess", L"pid", RRF_RT_REG_DWORD, nullptr, &pid,
                 &size);
    return pid;
}

bool under_wine() {
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll && GetProcAddress(ntdll, "wine_get_version");
}

std::vector<fs::path> config_files() {
    std::vector<fs::path> files;
    std::wstring steam = registry_text(L"Software\\Valve\\Steam", L"SteamPath");
    std::error_code error;
    if (steam.empty() || under_wine()) {
        return files;
    }
    for (const auto& account : fs::directory_iterator(fs::path(steam) / L"userdata", error)) {
        fs::path file = account.path() / L"config" / L"localconfig.vdf";
        if (fs::is_regular_file(file, error)) {
            files.push_back(file);
        }
    }
    return files;
}

bool run_steam(const std::wstring& steam_exe, const std::wstring& arguments) {
    std::wstring command = L"\"" + steam_exe + L"\"" + arguments;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(steam_exe.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                        &process)) {
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}

// Steam's running process, or null. The registry's pid may be stale (Steam crashed) and reused by another program, so
// the process must be steam.exe. `refused`: Windows does not let us look (Steam runs as administrator).
HANDLE open_steam(bool& refused) {
    refused = false;
    DWORD pid = steam_process_id();
    if (!pid) {
        return nullptr;
    }
    HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) {
        refused = GetLastError() == ERROR_ACCESS_DENIED;
        return nullptr;
    }
    wchar_t name[MAX_PATH * 2] = {};
    DWORD size = MAX_PATH * 2;
    bool steam = QueryFullProcessImageNameW(process, 0, name, &size) &&
                 _wcsicmp(fs::path(name).filename().c_str(), L"steam.exe") == 0 &&
                 WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    if (!steam) {
        CloseHandle(process);
        return nullptr;
    }
    return process;
}

// Whether a process with this id still runs, without opening it (a Steam running as administrator cannot be opened).
// Steam clears its registry pid when its shutdown begins, before it has written its files, so that pid is no sign.
bool process_listed(DWORD pid) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return true;
    }
    PROCESSENTRY32W entry{sizeof(entry)};
    bool listed = false;
    for (BOOL more = Process32FirstW(snapshot, &entry); more && !listed; more = Process32NextW(snapshot, &entry)) {
        listed = entry.th32ProcessID == pid;
    }
    CloseHandle(snapshot);
    return listed;
}

// Asks Steam to end (it writes its files first) and waits for its process to be gone.
bool shut_down(const std::wstring& steam_exe) {
    bool refused = false;
    DWORD pid = steam_process_id();
    HANDLE steam = open_steam(refused);
    if (!steam && !refused) {
        return true;  // ended meanwhile
    }
    bool asked = run_steam(steam_exe, L" -shutdown");
    bool ended = false;
    if (steam) {
        ended = asked && WaitForSingleObject(steam, SHUTDOWN_WAIT_MS) == WAIT_OBJECT_0;
        CloseHandle(steam);
    } else {
        for (DWORD waited = 0; asked && !ended && waited < SHUTDOWN_WAIT_MS; waited += 500) {
            Sleep(500);
            ended = !process_listed(pid);
        }
    }
    return ended;
}

// Steam's main window is on screen; else it ran in the tray (started with -silent) and goes back there.
bool steam_window_shown() {
    HWND window = FindWindowW(nullptr, L"Steam");
    return window && IsWindowVisible(window);
}

// The whole file or nothing: a temporary file next to it takes its place.
bool replace_file(const fs::path& file, const std::string& text) {
    fs::path temporary = file;
    temporary += L".resurvarium_tmp";
    HANDLE out = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    bool ok = WriteFile(out, text.data(), (DWORD)text.size(), &written, nullptr) && written == text.size() &&
              FlushFileBuffers(out);
    CloseHandle(out);
    ok = ok && MoveFileExW(temporary.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) {
        DeleteFileW(temporary.c_str());
    }
    return ok;
}

}  // namespace

std::string without_option(const std::string& vdf, bool any);

bool is_ours(const std::string& option) {
    const std::string tail = "\" %command%";
    std::string text = lower(option);
    if (text.size() < tail.size() + 2 || text[0] != '"' || text.compare(text.size() - tail.size(), tail.size(), tail) != 0) {
        return false;
    }
    std::string exe = text.substr(1, text.size() - tail.size() - 1);
    if (exe.find('"') != std::string::npos) {
        return false;
    }
    std::string name = exe.substr(exe.find_last_of("\\/") == std::string::npos ? 0 : exe.find_last_of("\\/") + 1);
    return name == "resurvariumlauncher.exe" || name == "resurvarium.exe";
}

std::string option_of(const std::string& vdf) {
    std::vector<Token> tokens = tokenize(vdf);
    Places places = find_places(tokens);
    return places.option_key < 0 ? "" : tokens[places.option_key + 1].text;
}

std::string with_option(const std::string& vdf, const std::string& value, bool replace_own) {
    std::vector<Token> tokens = tokenize(vdf);
    Places places = find_places(tokens);
    if (value.empty()) {
        return places.option_key < 0 || (!replace_own && !is_ours(tokens[places.option_key + 1].text)) ? vdf
                                                                                                         : without_option(vdf, true);
    }
    if (places.option_key >= 0) {
        const Token& current = tokens[places.option_key + 1];
        if (current.text == value || (!replace_own && !current.text.empty() && !is_ours(current.text))) {
            return vdf;
        }
        return vdf.substr(0, current.begin) + quoted(value) + vdf.substr(current.end);
    }
    std::string option = "\"LaunchOptions\"\t\t" + quoted(value);
    if (places.app_close >= 0) {
        return insert_before(vdf, tokens[places.app_close].begin, {option});
    }
    if (places.apps_close >= 0) {
        return insert_before(vdf, tokens[places.apps_close].begin,
                             {quoted(APP_ID), "{", "\t" + option, "}"});
    }
    return vdf;
}

std::string without_option(const std::string& vdf, bool any) {
    std::vector<Token> tokens = tokenize(vdf);
    Places places = find_places(tokens);
    if (places.option_key < 0 || (!any && !is_ours(tokens[places.option_key + 1].text))) {
        return vdf;
    }
    size_t start = line_start(vdf, tokens[places.option_key].begin);
    size_t end = vdf.find('\n', tokens[places.option_key + 1].end);
    end = end == std::string::npos ? vdf.size() : end + 1;
    return vdf.substr(0, start) + vdf.substr(end);
}

std::string without_option(const std::string& vdf) {
    return without_option(vdf, false);
}

std::string connected(const std::string& vdf, bool on, const std::string& value, std::string& own) {
    std::string current = option_of(vdf);
    if (on) {
        if (!current.empty() && !is_ours(current)) {
            if (current.find_first_of("\t\r\n") != std::string::npos) {
                return vdf;  // could not be put back: the player's option stays
            }
            own = current;
        }
        return with_option(vdf, value, true);
    }
    if (!is_ours(current)) {
        return vdf;
    }
    std::string back = own;
    own.clear();
    return back.empty() ? without_option(vdf) : with_option(vdf, back, true);
}

bool available() {
    if (under_wine()) {
        return false;
    }
    std::error_code error;
    for (const fs::path& library : game::steam_libraries()) {
        if (fs::exists(library / L"steamapps" / L"appmanifest_355840.acf", error)) {
            return true;
        }
    }
    return false;
}

bool steam_running() {
    bool refused = false;
    HANDLE steam = open_steam(refused);
    if (!steam) {
        return refused;
    }
    CloseHandle(steam);
    return true;
}

bool game_running() {
    DWORD app = registry_number(L"Software\\Valve\\Steam", L"RunningAppID");
    return app != 0;
}

bool started_by_steam() {
    wchar_t app_id[16] = {};
    DWORD length = GetEnvironmentVariableW(L"SteamAppId", app_id, 16);
    return length > 0 && length < 16 && wcscmp(app_id, L"355840") == 0;
}

bool ours_set() {
    for (const fs::path& file : config_files()) {
        if (is_ours(option_of(core::read_file(file)))) {
            return true;
        }
    }
    return false;
}

Remembered load_remembered(const fs::path& file) {
    Remembered remembered;
    std::istringstream lines(core::read_file(file));
    for (std::string line; std::getline(lines, line);) {
        size_t tab = line.find('\t');
        if (tab != std::string::npos && tab > 0) {
            remembered[line.substr(0, tab)] = line.substr(tab + 1);
        }
    }
    return remembered;
}

void save_remembered(const fs::path& file, const Remembered& remembered) {
    std::error_code error;
    if (remembered.empty()) {
        fs::remove(file, error);
        return;
    }
    std::string text;
    for (const auto& [account, option] : remembered) {
        text += account + "\t" + option + "\n";
    }
    replace_file(file, text);
}

Result connect(bool on, const fs::path& launcher, Remembered& remembered) {
    std::wstring steam_exe = registry_text(L"Software\\Valve\\Steam", L"SteamExe");
    if (under_wine()) {
        return Result::failure("steam_wine", "Steam's launch option cannot be set from Wine");
    }
    bool was_running = steam_running();
    if (was_running && game_running()) {
        return Result::failure("steam_game", "a Steam game is running; Steam is not closed under it");
    }
    bool tray = was_running && !steam_window_shown();
    if (was_running && !shut_down(steam_exe)) {
        return Result::failure("steam_running", "Steam did not close; Survarium's launch option is unchanged");
    }
    std::string value = on ? "\"" + core::narrow(launcher.wstring()) + "\" %command%" : "";
    std::string problems;
    for (const fs::path& file : config_files()) {
        std::string account = core::narrow(file.parent_path().parent_path().filename().wstring());
        std::string old = core::read_file(file);
        std::string own = remembered.count(account) ? remembered[account] : "";
        std::string changed = connected(old, on, value, own);
        // written only when the change reads back as meant
        bool meant = on ? option_of(changed) == value : !is_ours(option_of(changed));
        if (changed == old || !meant) {
            continue;
        }
        if (!replace_file(file, changed)) {
            problems += " " + core::narrow(file.wstring());
            continue;
        }
        if (own.empty()) {
            remembered.erase(account);
        } else {
            remembered[account] = own;
        }
    }
    if (was_running) {
        run_steam(steam_exe, tray ? L" -silent" : L"");
    }
    return problems.empty() ? Result::success()
                            : Result::failure("steam_config", "could not write Steam's settings:" + problems);
}

}  // namespace steam_option
