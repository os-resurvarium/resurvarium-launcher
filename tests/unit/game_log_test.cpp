// The game's log capture (src/app/game.h start_logged) with a stand-in game: every line reaches the file as it is
// written, so a game that is killed leaves its log.   game_log_test <game_stub.exe>
#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <set>
#include <string>

#include "../../src/app/game.h"
#include "../../src/core.h"

namespace fs = std::filesystem;

namespace {

int failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failures += ok ? 0 : 1;
}

bool contains(const fs::path& file, const char* text) {
    return core::read_file(file).find(text) != std::string::npos;
}

// Polls: the stand-in writes from another process.
bool appears(const fs::path& file, const char* text, int seconds) {
    for (int tenth = 0; tenth < seconds * 10; tenth++) {
        if (contains(file, text)) {
            return true;
        }
        Sleep(100);
    }
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::printf("usage: game_log_test <game_stub.exe>\n");
        return 2;
    }
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path folder = fs::path(temp) / (L"resurvarium_game_log_test_" + std::to_wstring(GetCurrentProcessId()));
    fs::path exe = game::exe_of(folder);
    std::error_code error;
    fs::create_directories(exe.parent_path(), error);
    fs::copy_file(argv[1], exe, fs::copy_options::overwrite_existing, error);
    fs::path log = folder / L"game_log.txt";
    std::string problem;

    HANDLE clean = game::start_logged(exe, "clean.example:1", "english", log, problem);
    expect(clean != nullptr, "the stand-in game starts");
    expect(clean && WaitForSingleObject(clean, 20000) == WAIT_OBJECT_0, "the handle ends when the game has ended");
    expect(contains(log, "stub: started with") && contains(log, "-server=clean.example:1 -localization=english") &&
               contains(log, "-log_to_stdout") && contains(log, "stub: ended"),
           "a game that ends leaves its whole log, and it got its options");
    if (clean) {
        CloseHandle(clean);
    }

    HANDLE mixed = game::start_logged(exe, "mixed.example:1", "english", log, problem);
    expect(mixed && WaitForSingleObject(mixed, 20000) == WAIT_OBJECT_0, "the game writing warnings meanwhile ends");
    std::string text = core::read_file(log);
    std::set<std::string> lines;
    for (size_t start = 0, end = 0; start < text.size(); start = end + 1) {
        end = std::min(text.find('\n', start), text.size());
        lines.insert(text.substr(start, end - start - (end > start && text[end - 1] == '\r' ? 1 : 0)));
    }
    int whole = 0;
    for (int line = 0; line < 300; line++) {
        whole += lines.count("lobby <info>\t[00:07:18.704]\tconnection_successful: " + std::to_string(line)) ? 1 : 0;
    }
    expect(whole == 300 && text.find("warning") == std::string::npos,
           "warnings written meanwhile never cut into the game's lines (" + std::to_string(whole) + " of 300 whole)");
    expect(contains(game::warnings_of(log), "warning: No playback frame available"),
           "the warnings have a file of their own");
    if (mixed) {
        CloseHandle(mixed);
    }

    HANDLE stuck = game::start_logged(exe, "hang.example:1", "english", log, problem);
    expect(stuck && appears(log, "stub: started with", 20), "a running game's line is in the file while it still runs");
    game::close(game::running(folder));  // as the launcher closes a stuck game: by its process id
    expect(stuck && WaitForSingleObject(stuck, 20000) == WAIT_OBJECT_0, "the handle ends when the game was killed");
    expect(contains(log, "stub: started with") && !contains(log, "stub: ended"),
           "a killed game leaves every line it had logged");
    if (stuck) {
        CloseHandle(stuck);
    }
    fs::remove_all(folder, error);
    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
