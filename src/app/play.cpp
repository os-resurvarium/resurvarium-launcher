#include "play.h"

#include <ctime>
#include <fstream>
#include <thread>

#include "../core.h"
#include "account.h"
#include "app_state.h"
#include "check.h"
#include "game.h"
#include "ui_bridge.h"
#include "window.h"

namespace fs = std::filesystem;

namespace play {

namespace {

std::string start_summary() {
    const std::vector<fs::path>& mounted = app.runtime.packages;
    if (!app.runtime_ready) {
        return "without the runtime (plain game, no packages)";
    }
    std::string names;
    for (const fs::path& package : mounted) {
        names += (names.empty() ? "" : ", ") + core::narrow(package.filename().wstring());
    }
    std::string why_none = !app.settings.visual_patch    ? "visual patch off"
                           : app.patch_problem.empty() ? "none proven"
                                                       : "visual patch not applied: " + app.patch_problem;
    std::string packages = names.empty() ? "no packages (" + why_none + ")"
                                         : "runtime.cfg mounts " + std::to_string(mounted.size()) + " package(s) (" +
                                               names + ")";
    // the UI archive comes only with the development starter
    return "with the runtime: " + packages + ", no UI archive";
}

std::string head_of(const fs::path& file, size_t bytes) {
    std::ifstream in(file, std::ios::binary);
    std::string head(bytes, 0);
    in.read(&head[0], static_cast<std::streamsize>(bytes));
    head.resize(static_cast<size_t>(in.gcount()));
    return head;
}

// What the ended game's own log says about its start: a sign-in that was taken and a lobby that never opened, through
// an entry the check had passed, is the one case the check cannot see. The entry steps back for the next start
// (reach::Trouble); the launcher never starts the game again by itself.
void note_ended_game(const fs::path& game_log) {
    // the sign-in and the lobby's opening come in the log's first lines; a long match's log is not read whole
    std::string head = head_of(game_log, 2 << 20);
    bool signed_in = reach::log_signed_in(head);
    bool lobby_opened = reach::log_lobby_opened(head);
    long long now = static_cast<long long>(time(nullptr));
    std::string before = reach::to_text(app.trouble);
    bool failed = reach::note_start(app.trouble, app.started_entry, app.started_usable, signed_in, lobby_opened, now,
                                    app.reach.network);
    if (failed) {
        log_line("connection: the game signed in through entry " + app.started_entry +
                 " but its lobby did not open, although the connection check had passed; the next start checks again");
        app.connection_note = "lobby_failed";
        app.note_entry = app.started_entry;
        app.check_connection = true;
    } else if (lobby_opened) {
        app.connection_note.clear();
    }
    if (reach::to_text(app.trouble) != before) {
        app.settings.lobby_trouble = reach::to_text(app.trouble);
        settings::save(app.settings);
    }
}

}  // namespace

void start() {
    if (app.phase != "ready" || app.play_after_check) {
        return;
    }
    app.play_after_check = true;
    check::start();
}

void launch() {
    app.problem.clear();
    if (app.runtime_ready) {
        runtime_files::Config config = start_config();
        config.packages = app.runtime.packages;
        config.features_off = app.runtime.features_off;
        config.release = app.runtime.release;
        config.checked = app.runtime.checked;
        Result written = runtime_files::write(app.folder, config);
        if (!written.ok) {
            log_line("runtime.cfg not rewritten, the last one is used: " + written.detail);
        }
        std::error_code ignored;
        fs::remove(config.log, ignored);  // the runtime appends: one log per start
    }
    if (!app.settings.token.empty()) {  // signed in: the game opens on the same account; signed out: user.cfg untouched
        std::string note = game::remember_login(app.settings.email);
        if (!note.empty()) {
            log_line(note);
        }
    }
    account::report_start(app.settings.installed_release);
    std::string error;
    std::string server = play_server();
    app.started_entry = play_entry();
    bool measured = app.reach_chosen >= 0 && app.reach_chosen < static_cast<int>(app.reach.entries.size());
    app.started_usable = measured && reach::usable(app.reach.entries[app.reach_chosen]);
    app.game = game::start(app.folder, server, app.settings.voice, logs_folder() / L"game_log.txt", error);
    if (!app.game) {
        log_line("the game did not start: " + error);
        MessageBoxW(app.window, core::widen(error).c_str(), L"Resurvarium", MB_ICONERROR);
        return;
    }
    log_line("game started from " + core::narrow(app.folder.wstring()) + " " + start_summary() + ", server " + server +
             (app.started_entry.empty() ? "" : " (entry " + app.started_entry + ")"));
    app.phase = "running";
    ui::send_state();
    account::refresh_presence();
    if (app.settings.hide) {
        ShowWindow(app.window, SW_HIDE);
    }
}

void watch() {
    if (app.game && WaitForSingleObject(app.game, 0) == WAIT_OBJECT_0) {
        CloseHandle(app.game);
        app.game = nullptr;
        account::clear_presence();
        ShowWindow(app.window, SW_SHOW);
        SetForegroundWindow(app.window);
        HWND window = app.window;
        fs::path game_log = logs_folder() / L"game_log.txt";
        note_ended_game(game_log);
        fs::path logs = logs_folder();
        std::thread([game_log, logs, window] {
            game::save_logs(game_log, logs);
            PostMessageW(window, WM_APP_LOGS, 0, 0);
        }).detach();
        return;
    }
    if ((app.phase == "ready" || app.phase == "stuck") && !app.checking && app.job.empty()) {
        bool stuck = !game::running(app.folder).empty();
        if (app.phase == "ready" && stuck) {
            app.phase = "stuck";
            ui::send_state();
        } else if (app.phase == "stuck" && !stuck) {
            check::start();  // the runtime is proven again before Play
        }
    }
}

void close_stuck() {
    if (app.phase == "stuck") {
        game::close(game::running(app.folder));
        check::start();
    }
}

}  // namespace play
