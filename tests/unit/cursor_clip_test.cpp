// When the runtime holds the cursor in the game window (runtime/features/cursor_clip.h). Pure decisions only: the
// test never clips the real cursor of the machine it runs on.
#include <cstdio>

#include "../../runtime/features/cursor_clip.h"

namespace {

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += ok ? 0 : 1;
}

}  // namespace

int main() {
    using runtime::features::cursor_clip::needs_clip;
    using runtime::features::cursor_clip::wanted;
    RECT window{1920, 0, 3840, 1080};  // a game on the second monitor
    auto held = wanted(true, false, window);
    expect(held && held->left == 1920 && held->right == 3840 && held->bottom == 1080,
           "in front and shown: the cursor is held in the window's client area");
    expect(!wanted(false, false, window), "another program in front (alt-tab): the cursor goes free");
    expect(!wanted(true, true, window), "minimised: the cursor goes free");
    expect(!wanted(true, false, RECT{100, 100, 100, 400}), "a window with no area: nothing to hold the cursor in");

    expect(needs_clip(false, window, window), "not held yet: clip");
    expect(!needs_clip(true, window, window), "held and Windows still has the same clip: nothing to do");
    RECT moved{1900, 0, 3820, 1080};
    expect(needs_clip(true, window, moved), "the window moved: clip again");
    RECT whole_desktop{0, 0, 3840, 1080};
    expect(needs_clip(true, whole_desktop, window), "Windows dropped the clip (it spans the desktop again): clip again");
    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
