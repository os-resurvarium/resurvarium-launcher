// The runtime's build gate: only the 0.69d survarium.exe passes. RESURVARIUM_GAME_COPY adds the real exe (only read).
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>

#include "../../runtime/core/build.h"

namespace fs = std::filesystem;

namespace {

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += ok ? 0 : 1;
}

}  // namespace

int main() {
    expect(!runtime::build::known(), "this test program is not the game: the runtime would change nothing");
    expect(!runtime::build::headers_match(GetModuleHandleW(nullptr)), "... nor do its headers match the game's");
    expect(!runtime::build::headers_match(GetModuleHandleW(L"kernel32.dll")), "a system DLL does not match");
    expect(!runtime::build::headers_match(nullptr), "no module, no match");

    wchar_t copy[MAX_PATH] = {};
    if (GetEnvironmentVariableW(L"RESURVARIUM_GAME_COPY", copy, MAX_PATH)) {
        fs::path exe = fs::path(copy) / L"game" / L"binaries" / L"x64" / L"survarium.exe";
        // mapped as an image without running it; the low bits of the handle mark such a mapping
        HMODULE image = LoadLibraryExW(exe.c_str(), nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        const void* base = reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(image) & ~uintptr_t{3});
        expect(image && runtime::build::headers_match(base), "the 0.69d survarium.exe matches");
        if (image) {
            FreeLibrary(image);
        }
    } else {
        std::printf("skip the real exe: RESURVARIUM_GAME_COPY is not set\n");
    }
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
