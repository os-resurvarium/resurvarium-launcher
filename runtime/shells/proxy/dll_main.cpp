// The proxy vostok_scaleform.dll: forwards to vostok_scaleform_orig.dll and starts the runtime from runtime.cfg.
#include <windows.h>

#include <cstdio>
#include <string>

#include "../../../src/common.h"
#include "../../runtime.h"

namespace {

constexpr size_t MAX_SETTINGS = 64 * 1024;

std::wstring own_folder(HINSTANCE instance) {
    wchar_t path[MAX_PATH * 4];
    DWORD length = GetModuleFileNameW(instance, path, MAX_PATH * 4);
    std::wstring folder(path, length);
    return folder.substr(0, folder.find_last_of(L'\\'));
}

bool read_settings_file(const std::wstring& path, std::string& text) {
    FILE* file = _wfopen(path.c_str(), L"rb");
    if (!file) {
        return false;
    }
    char buffer[4096];
    size_t got = 0;
    while ((got = fread(buffer, 1, sizeof(buffer), file)) > 0 && text.size() <= MAX_SETTINGS) {
        text.append(buffer, got);
    }
    fclose(file);
    return text.size() <= MAX_SETTINGS;
}

// The real command line: no hook is in yet.
bool self_test_start() {
    std::wstring line = GetCommandLineW();
    std::wstring option = SELF_TEST_OPTION;
    for (size_t at = line.find(option); at != std::wstring::npos; at = line.find(option, at + 1)) {
        size_t end = at + option.size();
        if (at > 0 && line[at - 1] == L' ' && (end == line.size() || line[end] == L' ')) {
            return true;
        }
    }
    return false;
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        bool self_test = self_test_start();
        std::wstring file = own_folder(instance) + (self_test ? L"\\runtime_selftest.cfg" : L"\\runtime.cfg");
        std::string text;
        if (read_settings_file(file, text)) {
            runtime::Settings settings = runtime::parse_settings(text);
            settings.self_test = self_test;  // only the option: a stray "self_test = 1" in runtime.cfg never ends a game
            runtime::start(settings);
        }
        if (self_test) {
            TerminateProcess(GetCurrentProcess(), SELFTEST_FAILED);  // a self-test start never runs the game itself
        }
    }
    return TRUE;
}
