// The VICTORY / DEFEAT banner that stays over every later match: the game takes it down only on the key press in the
// winner scene, so a player who leaves that scene another way (a lost connection) keeps it. The HUD movie has its own
// remove_victory_splash, which the game never calls: here it runs at every match's HUD start.
#include <cstdint>

#include "../core/log.h"
#include "../core/memory.h"
#include "../feature.h"
#include "../flash/bridge.h"

namespace runtime::features::victory_banner {
namespace {

// A step of the HUD start (0x20019f980), right before the game clears its own "banner shown" flag (hud + 0x79ec)
constexpr uint64_t HUD_START_CALL = 0x2001a0e6dull;
constexpr uint8_t HUD_START_CALL_BYTES[5] = {0xe8, 0x7e, 0x46, 0x00, 0x00};
using HudStep = void (*)(void* hud, bool flag);
const HudStep game_hud_step = (HudStep)0x2001a54f0ull;
// hud -> its movie's holder -> the movie, as the game reads it for every HUD call
constexpr size_t HUD_MOVIE_HOLDER = 0x10;
constexpr size_t HOLDER_MOVIE = 0x208;

bool hooked = false;

void hud_step(void* hud, bool flag) {
    game_hud_step(hud, flag);
    void* holder = *(void**)((uint8_t*)hud + HUD_MOVIE_HOLDER);
    void* movie = holder ? *(void**)((uint8_t*)holder + HOLDER_MOVIE) : nullptr;
    if (movie) {
        flash::api.invoke(movie, "root.remove_victory_splash", nullptr, nullptr, 0);
    }
}

}  // namespace

bool install(const Start& start) {
    if (!start.flash) {
        log::line("patch 'victory banner': off (no bridge to the game's movies)");
        return true;
    }
    hooked = memory::redirect_call(HUD_START_CALL, HUD_START_CALL_BYTES, (void*)&hud_step);
    log::line("patch 'victory banner': %s", hooked ? "on" : "off (call site not found)");
    return hooked;
}

bool self_test() {
    return !hooked || !memory::holds(HUD_START_CALL, HUD_START_CALL_BYTES, sizeof(HUD_START_CALL_BYTES));
}

const Registration registration{{"victory_banner", install, nullptr, self_test}};

}  // namespace runtime::features::victory_banner
