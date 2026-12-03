#include "cursor_clip.h"

#include <cstdlib>

#include "../core/log.h"
#include "../feature.h"

namespace runtime::features::cursor_clip {
namespace {

constexpr ULONGLONG CHECK_MS = 50;  // the window can move or lose the clip; the loop calls far more often than this

// No lock: the loops and the window procedure share the main thread.
bool enabled = false;
bool held = false;
ULONGLONG checked = 0;

// The foreground window's client area on screen, when the window is this process's.
std::optional<RECT> game_window() {
    HWND front = GetForegroundWindow();
    DWORD process = 0;
    if (!front || !GetWindowThreadProcessId(front, &process) || process != GetCurrentProcessId()) {
        return wanted(false, false, RECT{});
    }
    RECT client{};
    POINT top_left{0, 0};
    if (!GetClientRect(front, &client) || !ClientToScreen(front, &top_left)) {
        return std::nullopt;
    }
    RECT on_screen{top_left.x, top_left.y, top_left.x + client.right, top_left.y + client.bottom};
    return wanted(true, IsIconic(front) != FALSE, on_screen);
}

void release_at_exit() {
    release();
}

bool install(const Start&) {
    enabled = true;
    std::atexit(release_at_exit);
    log::line("patch 'cursor held in the game window': on");
    return true;
}

}  // namespace

void hold() {
    if (!enabled) {
        return;
    }
    ULONGLONG now = GetTickCount64();
    if (now - checked < CHECK_MS) {
        return;
    }
    checked = now;
    std::optional<RECT> target = game_window();
    if (!target) {
        release();
        return;
    }
    RECT current{};
    GetClipCursor(&current);
    if (needs_clip(held, current, *target)) {
        held = ClipCursor(&*target) != FALSE;
    }
}

void release() {
    if (held) {
        ClipCursor(nullptr);
        held = false;
    }
}

const Registration registration{{"cursor_clip", install}};

}  // namespace runtime::features::cursor_clip
