// Focus while loading: out of focus the game stops ticking, and back in front Flash crashes on the time jump. Until
// the lobby opens, the game is told its window is in front and never sees focus messages.
#include <windows.h>

#include <atomic>
#include <cstdint>

#include "../core/diagnostics.h"
#include "../core/imports.h"
#include "../core/log.h"
#include "../core/memory.h"
#include "../feature.h"

namespace runtime::features::loading_focus {
namespace {

// Both ways the lobby's subsystem activation is reached
constexpr uint64_t LOBBY_OPEN_CALL = 0x200274178ull;
constexpr uint8_t LOBBY_OPEN_CALL_BYTES[5] = {0xe8, 0xc3, 0x51, 0xf7, 0xff};
constexpr uint64_t LOBBY_OPEN_JUMP = 0x2001e9706ull;
constexpr uint8_t LOBBY_OPEN_JUMP_BYTES[5] = {0xe9, 0x35, 0xfc, 0xff, 0xff};
using SubsystemActivated = bool (*)(void* menu, void* name);
const SubsystemActivated game_subsystem_activated = (SubsystemActivated)0x2001e9340ull;
constexpr ULONGLONG LOADING_MAX_MS = 180000;  // a start that never reaches the lobby (login failed, an error box)

std::atomic<bool> lobby_open{false};
ULONGLONG loading_since = 0;
HWND(WINAPI* real_foreground_window)() = nullptr;
// No lock: the main thread only
HWND game_window = nullptr;
WNDPROC game_window_procedure = nullptr;

bool loading() {
    return !lobby_open && GetTickCount64() - loading_since < LOADING_MAX_MS;
}

bool subsystem_activated(void* menu, void* name) {
    if (!lobby_open.exchange(true)) {
        log::line("focus while loading: the lobby is open after %llu ms, focus changes reach the game again",
                  GetTickCount64() - loading_since);
        diagnostics::report("the lobby opened");
    }
    return game_subsystem_activated(menu, name);
}

bool is_focus_message(UINT message) {
    return message == WM_ACTIVATE || message == WM_SETFOCUS || message == WM_KILLFOCUS || message == WM_ACTIVATEAPP ||
           message == WM_NCACTIVATE || message == WM_IME_SETCONTEXT || message == WM_IME_NOTIFY;
}

LRESULT CALLBACK loading_window_procedure(HWND window, UINT message, WPARAM wparam, LPARAM lparam) {
    if (loading() && is_focus_message(message)) {
        return DefWindowProcA(window, message, wparam, lparam);
    }
    return CallWindowProcA(game_window_procedure, window, message, wparam, lparam);
}

BOOL CALLBACK find_game_window(HWND window, LPARAM) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (process != GetCurrentProcessId() || !IsWindowVisible(window) || GetWindow(window, GW_OWNER)) {
        return TRUE;
    }
    game_window = window;
    return FALSE;
}

HWND WINAPI loading_foreground_window() {
    HWND real = real_foreground_window();
    if (!loading()) {
        return real;
    }
    if (!game_window || !IsWindow(game_window)) {
        game_window = nullptr;
        EnumWindows(find_game_window, 0);
        if (game_window && !game_window_procedure) {
            game_window_procedure =
                (WNDPROC)SetWindowLongPtrA(game_window, GWLP_WNDPROC, (LONG_PTR)&loading_window_procedure);
            log::line("focus while loading: the game window %p is held in front until the lobby opens",
                      (void*)game_window);
            diagnostics::report("the game window appeared");  // the renderer is up: its DLLs are loaded
        }
    }
    return game_window ? game_window : real;
}

// Deferred: it loads user32.
void watch_foreground_window() {
    bool foreground = imports::redirect_delayed("user32.dll", "GetForegroundWindow", (void*)&loading_foreground_window,
                                                (void**)&real_foreground_window);
    log::line("patch 'focus while loading': foreground %s", foreground ? "on" : "off (import not found)");
}

}  // namespace

bool install(const Start& start) {
    loading_since = GetTickCount64();
    diagnostics::remember(start.settings.game_folder);
    bool call = memory::redirect_call(LOBBY_OPEN_CALL, LOBBY_OPEN_CALL_BYTES, (void*)&subsystem_activated);
    bool jump = memory::redirect_call(LOBBY_OPEN_JUMP, LOBBY_OPEN_JUMP_BYTES, (void*)&subsystem_activated, 0xe9);
    log::line("patch 'focus while loading': lobby signals %s / %s", call ? "on" : "off", jump ? "on" : "off");
    // with one signal missing the hold would last LOADING_MAX_MS: better not at all
    return call && jump;
}

const Registration registration{{"loading_focus", install, watch_foreground_window}};

}  // namespace runtime::features::loading_focus
