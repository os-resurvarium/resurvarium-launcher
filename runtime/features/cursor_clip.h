// Holds the cursor in the game window while the game has focus. The game turns the view from DirectInput without
// taking the mouse, so the hidden Windows cursor wandered on: onto a second monitor, where other programs got the
// scroll wheel and hover effects. Released on alt-tab and when the game shows its cursor. Its own switch
// (feature_off = cursor_clip); the hooks it needs are cursor_fix's.
#pragma once
#include <windows.h>

#include <optional>

namespace runtime::features::cursor_clip {

// A pass of the game's loop with its cursor hidden: hold the cursor in the window while it has focus.
void hold();

// The game showed its cursor or lost focus: let the cursor go.
void release();

// Where the cursor belongs: the game window's client area on screen, while that window is in front and shown.
inline std::optional<RECT> wanted(bool ours_in_front, bool minimised, const RECT& client_on_screen) {
    if (!ours_in_front || minimised || client_on_screen.right <= client_on_screen.left ||
        client_on_screen.bottom <= client_on_screen.top) {
        return std::nullopt;
    }
    return client_on_screen;
}

// Whether to clip again: nothing held yet, or the window moved or Windows dropped the clip.
inline bool needs_clip(bool held, const RECT& current, const RECT& target) {
    return !held || current.left != target.left || current.top != target.top || current.right != target.right ||
           current.bottom != target.bottom;
}

}  // namespace runtime::features::cursor_clip
