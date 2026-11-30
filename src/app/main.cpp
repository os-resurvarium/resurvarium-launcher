// The launcher's entry point: safe DLL loading, self-install or uninstall, one launcher at a time, then the window.
#include <windows.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>

#include <string>
#include <vector>

#include "../core.h"
#include "app_state.h"
#include "discord.h"
#include "jobs.h"
#include "release.h"
#include "self_install.h"
#include "ui_bridge.h"
#include "uninstall.h"
#include "version.h"
#include "window.h"

namespace fs = std::filesystem;

namespace {

constexpr wchar_t SINGLE_INSTANCE[] = L"Local\\ResurvariumLauncher";

bool has_option(const wchar_t* option) {
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    bool found = false;
    for (int index = 1; index < count && arguments; index++) {
        found = found || wcscmp(arguments[index], option) == 0;
    }
    LocalFree(arguments);
    return found;
}

fs::path own_exe() {
    wchar_t buffer[MAX_PATH * 4] = {};
    GetModuleFileNameW(nullptr, buffer, MAX_PATH * 4);
    return buffer;
}

fs::path game_folder(const settings::Settings& values) {
    return values.install_path.empty() ? fs::path() : fs::u8path(values.install_path);
}

// --uninstall comes from Windows' installed apps.
int run_uninstall() {
    settings::Settings values = settings::load();
    fs::path folder = game_folder(values);
    std::wstring keep_text = L"Remove the launcher, keep the game folder\n" + folder.wstring() +
                             L" stays as a plain Survarium.";
    TASKDIALOG_BUTTON buttons[] = {
        {1001, keep_text.c_str()},
        {1002, L"Remove the launcher and its game folder\nOnly files the launcher made go; the folder the game was set up from is never touched."},
    };
    TASKDIALOGCONFIG dialog{sizeof(dialog)};
    dialog.dwFlags = TDF_USE_COMMAND_LINKS | TDF_ALLOW_DIALOG_CANCELLATION;
    dialog.dwCommonButtons = TDCBF_CANCEL_BUTTON;
    dialog.pszWindowTitle = L"Resurvarium Launcher";
    dialog.pszMainInstruction = L"Uninstall the Resurvarium Launcher?";
    dialog.pszContent = L"Its settings, logs and downloaded packages are removed.";
    dialog.pButtons = buttons;
    dialog.cButtons = folder.empty() ? 1 : 2;
    int chosen = 0;
    if (FAILED(TaskDialogIndirect(&dialog, &chosen, nullptr, nullptr)) || (chosen != 1001 && chosen != 1002)) {
        return 1;
    }
    std::vector<std::string> notes;
    Result done = uninstall::run(self_install::standard(), own_exe(), folder, settings::data_folder(), chosen == 1001,
                                 notes);
    std::wstring text = done.ok ? L"The Resurvarium Launcher was removed." : L"The uninstall stopped: " +
                                                                                 core::widen(done.detail);
    for (const std::string& note : notes) {
        text += L"\n" + core::widen(note);
    }
    MessageBoxW(nullptr, text.c_str(), L"Resurvarium Launcher", done.ok ? MB_ICONINFORMATION : MB_ICONWARNING);
    if (done.ok && self_install::is_installed(self_install::standard(), own_exe())) {
        self_install::remove_after_exit(own_exe());
    }
    return done.ok ? 0 : 1;
}

// The value after `option` on the command line, or empty.
std::wstring option_value(const wchar_t* option) {
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    std::wstring value;
    for (int index = 1; index + 1 < count && arguments; index++) {
        if (wcscmp(arguments[index], option) == 0) {
            value = arguments[index + 1];
        }
    }
    LocalFree(arguments);
    return value;
}

void clean_chain(const fs::path& root) {
    std::string note = self_install::remove_chain(root, own_exe());
    if (!note.empty()) {
        log_line("self-install: " + note);
    }
}

// True when this process should end. Runs where it was started when it must not install (it is the copy an install
// started, or Windows gave no folder for programs): never a copy of a copy.
bool install_and_hand_over(HANDLE& single) {
    self_install::Places places = self_install::standard();
    fs::path exe = own_exe();
    bool handed_over = has_option(self_install::HANDED_OVER);
    if (handed_over) {
        std::wstring below = option_value(self_install::CLEAN_BELOW);
        if (!below.empty() && self_install::usable(below)) {
            clean_chain(below);  // what an older launcher's install loop left where this one was started
        }
    }
    if (has_option(L"--no-install") || handed_over || self_install::is_installed(places, exe)) {
        if (self_install::repair_entries(places, exe, LAUNCHER_VERSION)) {
            log_line("self-install: the uninstall entry and the shortcuts point at " +
                     core::narrow(places.program_folder.wstring()) + " again");
        }
        return false;
    }
    fs::path root = self_install::chain_root(exe.parent_path());
    Result installed = self_install::install(places, exe, LAUNCHER_VERSION);
    if (!installed.ok) {
        log_line("the launcher could not install itself, it runs from " + core::narrow(exe.wstring()) + ": " +
                 installed.detail);
        app.install_problem = installed.problem == "install_no_place" ? "no_place" : "failed";
        clean_chain(exe.parent_path());  // only below its own folder: it runs from there
        return false;
    }
    log_line("the launcher installed itself in " + core::narrow(places.program_folder.wstring()));
    if (single) {
        CloseHandle(single);  // the installed copy takes the single-instance lock
        single = nullptr;
    }
    fs::path target = self_install::installed_exe(places);
    std::wstring root_text = root.wstring();
    if (!root_text.empty() && root_text.back() == L'\\') {
        root_text += L'.';  // "F:\" would end in \", which the command line reads as a quote
    }
    std::wstring command = L"\"" + target.wstring() + L"\" " + self_install::HANDED_OVER + L" " +
                           self_install::CLEAN_BELOW + L" \"" + root_text + L"\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (CreateProcessW(target.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       target.parent_path().c_str(), &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
    return true;
}

}  // namespace

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int show) {
    // DLLs only from System32 (a planted DLL next to a downloaded exe is never loaded); no loader error boxes
    SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32);
    SetErrorMode(SEM_FAILCRITICALERRORS);
    release::after_update(GetCommandLineW());  // after an update: the old launcher has ended and its .old is gone
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        MessageBoxW(nullptr, L"Windows' COM could not start for the launcher.", L"Resurvarium Launcher", MB_ICONERROR);
        return 1;
    }
    HANDLE single = CreateMutexW(nullptr, TRUE, SINGLE_INSTANCE);
    bool another = GetLastError() == ERROR_ALREADY_EXISTS;
    if (has_option(L"--uninstall")) {
        if (another) {
            MessageBoxW(nullptr, L"Close the Resurvarium Launcher first, then uninstall it.", L"Resurvarium Launcher",
                        MB_ICONWARNING);
            return 1;
        }
        int result = run_uninstall();
        if (single) {
            CloseHandle(single);
        }
        return result;
    }
    if (another) {
        window::show_running();
        return 0;
    }
    if (install_and_hand_over(single)) {
        CoUninitialize();
        return 0;
    }
    app.instance = instance;
    app.settings = settings::load();
    app.trouble = reach::trouble_from(app.settings.lobby_trouble);
    jobs::recover_move();  // before the first check: the setting must point at the one complete game folder
    app.window = window::create(instance, show);
    ui::create_view();
    HWND handle = app.window;
    discord::start([handle](const std::string& secret) { deliver(handle, WM_APP_JOIN, new std::string(secret)); });
    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    CoUninitialize();
    if (single) {
        CloseHandle(single);
    }
    return 0;
}
