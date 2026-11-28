#include "play.h"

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
    app.game = game::start(app.folder, app.settings.server, app.settings.voice, logs_folder() / L"game_log.txt", error);
    if (!app.game) {
        log_line("the game did not start: " + error);
        MessageBoxW(app.window, core::widen(error).c_str(), L"Resurvarium", MB_ICONERROR);
        return;
    }
    log_line("game started from " + core::narrow(app.folder.wstring()) + " " + start_summary());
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
