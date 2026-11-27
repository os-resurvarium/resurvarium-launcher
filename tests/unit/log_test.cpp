// The runtime's log never writes into a hard-linked file (a game folder's link shares its data with Steam's file).
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "../../runtime/core/log.h"
#include "../../src/core.h"

namespace fs = std::filesystem;

int main() {
    int failures = 0;
    auto expect = [&](bool ok, const char* what) {
        std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
        failures += ok ? 0 : 1;
    };
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path root = fs::path(temp) / L"resurvarium_log_test";
    fs::remove_all(root);
    fs::create_directories(root);
    fs::path steam_file = root / L"steam.txt";
    std::ofstream(steam_file, std::ios::binary) << "Steam's file";
    fs::path link = root / L"hook.log";
    expect(CreateHardLinkW(link.c_str(), steam_file.c_str(), nullptr) != 0, "a hard link to the file");
    runtime::log::open(link.wstring());
    runtime::log::line("must not land in Steam's file");
    runtime::log::close();
    expect(core::read_file(steam_file) == "Steam's file", "a log path that is a hard link is not written");
    fs::path own = root / L"own.log";
    runtime::log::open(own.wstring());
    runtime::log::line("a line");
    runtime::log::close();
    expect(core::read_file(own).find("a line") != std::string::npos, "a file of its own is written");
    fs::remove_all(root);
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
