// The launcher's window and the hand-over of a worker's result to the window's thread.
#pragma once
#include <windows.h>

#include <string>

#include "update.h"

constexpr UINT WM_APP_CHECKED = WM_APP + 1;   // lParam: check::Found*
constexpr UINT WM_APP_SERVER = WM_APP + 2;    // lParam: std::string* (empty when unreachable)
constexpr UINT WM_APP_LOGS = WM_APP + 3;
constexpr UINT WM_APP_ACCOUNT = WM_APP + 4;   // lParam: account::Reply*
constexpr UINT WM_APP_JOIN = WM_APP + 5;      // lParam: std::string* (the Join secret)
constexpr UINT WM_APP_UPDATED = WM_APP + 6;   // lParam: std::string* (the error; empty = done)
constexpr UINT WM_APP_PROGRESS = WM_APP + 7;  // lParam: std::string*
constexpr UINT WM_APP_JOB = WM_APP + 8;       // lParam: jobs::Done*
constexpr UINT WM_APP_STEAM = WM_APP + 9;     // lParam: std::string* (Start from Steam's error; empty = done)

// The window's thread deletes `payload` after use; deleted here when the window is gone.
template <typename Payload>
void deliver(HWND window, UINT message, Payload* payload) {
    if (!PostMessageW(window, message, 0, reinterpret_cast<LPARAM>(payload))) {
        delete payload;
    }
}

// A few times a second at most.
update::Report progress_reporter(HWND window);

namespace window {

HWND create(HINSTANCE instance, int show);

// False when none runs.
bool show_running();

}  // namespace window
