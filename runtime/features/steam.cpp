// Steam: the game shows as played on Steam (app 355840, with the overlay) and its own achievement sync runs, with the
// usual password sign-in. The client does both only in its Steam mode (-steam), whose sign-in is Steam's alone and
// cannot be checked without the publisher's key; so the runtime starts Steam itself and opens the two gates that ask
// for that mode (login client +0x610 == 2). Only with runtime.cfg's steam = 1, and only when Steam answers.
// The client links steam_api64.dll delay-loaded: its calls find the library this feature loaded, already started.
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "../core/log.h"
#include "../core/memory.h"
#include "../feature.h"

namespace runtime::features::steam {
namespace {

// Both gates compare the login's platform (login client +0x610) with 2, Steam's; ours signs in as 1.
const std::vector<memory::Patch> GATES = {
    // FUN_2001f2970: SteamAPI_RunCallbacks every 100 ms
    {"steam callbacks", 0x2001f2a62ull, {0x75, 0x1b}, {0x90, 0x90}},
    // FUN_200195660: every achievement update from the server (0xB9, 0x83[0x55] sub 2) goes to ISteamUserStats
    {"steam achievements", 0x2001956a9ull, {0x0f, 0x85, 0xd3, 0x00, 0x00, 0x00}, {0x90, 0x90, 0x90, 0x90, 0x90, 0x90}},
};

bool enabled = false;

// The client sets each Steam counter to our server's value (FUN_200195660, `call [r9+0x20]`), but a player of the
// original game can hold more on Steam: ISteamUserStats::SetStat(int32) is wrapped so a counter never goes down.
using GetStatInt = bool (*)(void* stats, const char* name, int32_t* value);
using SetStatInt = bool (*)(void* stats, const char* name, int32_t value);
GetStatInt get_stat = nullptr;
SetStatInt real_set_stat = nullptr;
std::atomic<bool> told_kept{false};

bool set_stat_never_lower(void* stats, const char* name, int32_t value) {
    int32_t current = 0;
    if (get_stat(stats, name, &current) && value < current) {
        if (!told_kept.exchange(true)) {
            log::line("steam: counter %s is higher on Steam (%d > %d): Steam keeps it, so do the others", name, current,
                      value);
        }
        return true;
    }
    return real_set_stat(stats, name, value);
}

// Each flat export is `mov rax,[rcx]; jmp [rax+slot]`: its bytes name the interface's slot of that function.
bool flat_slot_is(HMODULE steam, const char* export_name, uint8_t slot) {
    auto* code = (const uint8_t*)GetProcAddress(steam, export_name);
    const uint8_t expected[7] = {0x48, 0x8b, 0x01, 0x48, 0xff, 0x60, slot};
    return code && memcmp(code, expected, sizeof(expected)) == 0;
}

// GetStat(int32) at +0x10 and SetStat(int32) at +0x20 of the interface's table (the flat exports confirm it first).
bool guard_counters(HMODULE steam, void* stats) {
    constexpr size_t GET_STAT = 0x10 / sizeof(void*);
    constexpr size_t SET_STAT = 0x20 / sizeof(void*);
    if (!stats || !flat_slot_is(steam, "SteamAPI_ISteamUserStats_GetStat", 0x10) ||
        !flat_slot_is(steam, "SteamAPI_ISteamUserStats_SetStat", 0x20)) {
        return false;
    }
    void** table = *(void***)stats;
    get_stat = (GetStatInt)table[GET_STAT];
    real_set_stat = (SetStatInt)table[SET_STAT];
    DWORD protection = 0;
    if (!VirtualProtect(&table[SET_STAT], sizeof(void*), PAGE_READWRITE, &protection)) {
        return false;
    }
    table[SET_STAT] = (void*)&set_stat_never_lower;
    VirtualProtect(&table[SET_STAT], sizeof(void*), protection, &protection);
    return true;
}

// Runs with the deferred work (it loads a library): before the renderer starts, so the overlay can hook it.
void start_steam() {
    if (!enabled) {
        return;
    }
    // Steam's own start sets it; a start from anywhere else finds the app id here, not in the working folder
    SetEnvironmentVariableW(L"SteamAppId", L"355840");
    wchar_t exe[MAX_PATH * 4] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 4);
    std::wstring library = exe;
    library = library.substr(0, library.find_last_of(L"\\/") + 1) + L"steam_api64.dll";
    HMODULE steam = LoadLibraryW(library.c_str());
    auto init = steam ? (bool (*)())GetProcAddress(steam, "SteamAPI_Init") : nullptr;
    auto user_stats = steam ? (void* (*)())GetProcAddress(steam, "SteamUserStats") : nullptr;
    auto request_stats =
        steam ? (bool (*)(void*))GetProcAddress(steam, "SteamAPI_ISteamUserStats_RequestCurrentStats") : nullptr;
    if (!init || !user_stats || !request_stats) {
        log::line("steam: steam_api64.dll is missing or older (error %lu), the game starts without Steam", GetLastError());
        return;
    }
    // False when Steam is closed, signed out, or the account does not have Survarium: then nothing changes
    if (!init()) {
        log::line("steam: Steam did not answer (closed, signed out or no Survarium on this account), no Steam");
        return;
    }
    void* stats = user_stats();
    // the client sets achievements right after its own request: the stats must have arrived by the lobby
    bool requested = stats && request_stats(stats);
    // without the guard the sync stays shut: it would lower an original player's counters
    bool guarded = guard_counters(steam, stats);
    bool gates = guarded && memory::apply(GATES);
    log::line("steam: playing on Steam; stats %s; counters %s; achievement sync %s",
              requested ? "requested" : "not requested", guarded ? "never lowered" : "unguarded (another steam_api64)",
              gates ? "on" : "off");
}

bool install(const Start& start) {
    enabled = start.settings.option("steam") == "1";
    return true;
}

}  // namespace

const Registration registration{{"steam", install, start_steam}};

}  // namespace runtime::features::steam
