// The alt-tab freeze: the game's loops lower the cursor count on every pass, and on losing focus it raises it back one
// step at a time for minutes. Hiding only while the cursor shows keeps the count at -1.
#include <windows.h>

#include <cstdint>

#include "../core/log.h"
#include "../core/memory.h"
#include "../feature.h"
#include "cursor_clip.h"

namespace runtime::features::cursor_fix {
namespace {

struct CallSite {
    uint64_t address;
    uint8_t bytes[6];  // call [ShowCursor]
    bool show;
};

constexpr CallSite CALL_SITES[] = {
    {0x2000fc6b2ull, {0xff, 0x15, 0x68, 0xe7, 0xb2, 0x00}, false},  // the main loop
    {0x2000fd3d2ull, {0xff, 0x15, 0x48, 0xda, 0xb2, 0x00}, false},  // the loading loop
    {0x2000fbba2ull, {0xff, 0x15, 0x78, 0xf2, 0xb2, 0x00}, false},  // window procedure: activated
    {0x20041dee3ull, {0xff, 0x15, 0x37, 0xcf, 0x80, 0x00}, false},  // resize
    {0x2000fbc96ull, {0xff, 0x15, 0x84, 0xf1, 0xb2, 0x00}, true},   // window procedure: deactivated
};
constexpr ULONGLONG RECHECK_MS = 1000;  // the Steam overlay may show the cursor again

// No lock: the loops and the window procedure share the main thread.
bool cursor_hidden = false;
ULONGLONG cursor_checked = 0;

int WINAPI hide_cursor(BOOL) {
    cursor_clip::hold();
    ULONGLONG now = GetTickCount64();
    if (cursor_hidden && now - cursor_checked < RECHECK_MS) {
        return -1;
    }
    cursor_checked = now;
    int count = ShowCursor(FALSE);
    if (count < -1) {
        count = ShowCursor(TRUE);  // it was hidden already: undo this pass's step
    }
    cursor_hidden = count < 0;
    return count;
}

int WINAPI show_cursor(BOOL) {
    cursor_clip::release();
    cursor_hidden = false;
    return ShowCursor(TRUE);
}

}  // namespace

bool install(const Start&) {
    int applied = 0;
    for (const CallSite& site : CALL_SITES) {
        void* replacement = site.show ? (void*)&show_cursor : (void*)&hide_cursor;
        applied += memory::redirect_call(site.address, site.bytes, replacement) ? 1 : 0;
    }
    size_t sites = sizeof(CALL_SITES) / sizeof(CALL_SITES[0]);
    log::line("patch 'alt-tab freeze (cursor count)': %d of %zu call sites", applied, sites);
    return size_t(applied) == sites;
}

const Registration registration{{"cursor_fix", install}};

}  // namespace runtime::features::cursor_fix
