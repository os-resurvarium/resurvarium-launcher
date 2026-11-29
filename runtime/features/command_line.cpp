// The game's first GetCommandLine call comes after every DLL has started, outside the loader lock: the deferred work
// runs there, and a direct start gets the options it lacks.
#include <windows.h>

#include <ctime>
#include <mutex>
#include <string>

#include "../core/deferred.h"
#include "../core/imports.h"
#include "../core/log.h"
#include "../core/text.h"
#include "../feature.h"

namespace runtime::features::command_line {
namespace {

Settings settings;
std::once_flag first_call;
LPWSTR(WINAPI* real_command_line_w)() = nullptr;
LPSTR(WINAPI* real_command_line_a)() = nullptr;
std::wstring completed_w;  // the game keeps pointers to these for its whole life
std::string completed_a;

void append_missing(std::wstring& line, const wchar_t* option, const std::wstring& value) {
    if (!value.empty() && line.find(option) == std::wstring::npos) {
        line += L" ";
        line += option;
        line += value;
    }
}

bool open_launcher_if_stale() {
    long long now = (long long)time(nullptr);
    long long age = settings.checked > 0 ? now - settings.checked : -1;
    if (!settings.stale_check) {
        log::line("launcher check: %s (the stale check is off: the game starts as it is)",
                  age < 0 ? "never" : (std::to_string(age) + " s ago").c_str());
        return false;
    }
    if (settings.launcher.empty() || GetFileAttributesW(settings.launcher.c_str()) == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    if (age >= 0 && age < settings.stale_after_s) {
        return false;
    }
    std::wstring command = L"\"" + settings.launcher + L"\"";
    std::wstring folder = settings.launcher.substr(0, settings.launcher.find_last_of(L"\\/"));
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(settings.launcher.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, folder.c_str(),
                        &startup, &process)) {
        log::line("stale files: the launcher did not start (error %lu), the game starts as it is", GetLastError());
        return false;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    log::line("stale files: last checked %lld s ago, the launcher checks them first", now - settings.checked);
    return true;
}

void on_first_call() {
    deferred::run();
    if (open_launcher_if_stale()) {
        log::close();
        ExitProcess(0);
    }
    completed_w = real_command_line_w();
    size_t before = completed_w.size();
    append_missing(completed_w, L"-server=", settings.server);
    append_missing(completed_w, L"-localization=", settings.localization);
    append_missing(completed_w, L"-product_name=", settings.profile);
    if (completed_w.size() != before) {  // debug logging stalls the game
        append_missing(completed_w, L"-log_verbosity=", L"info");
        log::line("command line completed: %s", text::narrow(completed_w.substr(before)).c_str());
    }
    int size = WideCharToMultiByte(CP_ACP, 0, completed_w.c_str(), -1, nullptr, 0, nullptr, nullptr);
    completed_a.assign(size > 0 ? size - 1 : 0, '\0');
    if (size > 1) {
        WideCharToMultiByte(CP_ACP, 0, completed_w.c_str(), -1, completed_a.data(), size, nullptr, nullptr);
    }
}

LPWSTR WINAPI command_line_w() {
    std::call_once(first_call, on_first_call);
    return completed_w.data();
}

LPSTR WINAPI command_line_a() {
    std::call_once(first_call, on_first_call);
    return completed_a.data();
}

}  // namespace

bool install(const Start& start) {
    settings = start.settings;
    imports::Redirect redirects[] = {
        {"GetCommandLineW", (void*)command_line_w, (void**)&real_command_line_w},
        {"GetCommandLineA", (void*)command_line_a, (void**)&real_command_line_a},
    };
    int found = imports::redirect_kernel32(redirects, 2);
    log::line("command line: %d of 2 imports watched (the game's start runs the deferred work)", found);
    return found == 2;
}

// essential: the game's first GetCommandLine call runs every feature's deferred work
const Registration registration{{"command_line", install, nullptr, nullptr, true}};

}  // namespace runtime::features::command_line
