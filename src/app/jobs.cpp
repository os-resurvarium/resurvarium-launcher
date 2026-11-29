#include "jobs.h"

#include <memory>
#include <thread>

#include "../core.h"
#include "app_state.h"
#include "check.h"
#include "game.h"
#include "owned.h"
#include "resources.h"
#include "runtime_files.h"
#include "ui_bridge.h"
#include "window.h"

namespace fs = std::filesystem;

namespace jobs {

struct Done {
    std::string name;
    fs::path folder;  // a move: the new folder
    Result result;
    update::Summary summary;
    std::string note;  // the old folder's removal after a move
};

namespace {

// Copied on the window's thread.
struct Inputs {
    std::string name;
    fs::path source;
    fs::path folder;
    fs::path old_folder;  // a move: the folder to remove once the new one stands
    file_list::List list;
    HWND window = nullptr;
};

void set_up(const Inputs& inputs, Done& done) {
    update::Request request;
    request.source = inputs.source;
    request.folder = inputs.folder;
    request.list = inputs.list.base.empty() ? nullptr : &inputs.list;
    request.extras = runtime_files::extras(resources::proxy());
    request.full = inputs.name == "repair";
    fs::path folder = inputs.folder;
    request.game_running = [folder] { return !game::running(folder).empty(); };
    files::Hashes hashes(settings::data_folder() / L"file_hashes.txt");
    done.result = update::run(request, hashes, staging::network(), progress_reporter(inputs.window), app.cancel,
                              done.summary);
}

// The old folder of a move goes once the new one stands; what the player put there stays.
void remove_old(const Inputs& inputs, Done& done) {
    owned::Record record;
    if (inputs.old_folder.empty() || !owned::read(inputs.old_folder, record)) {
        return;
    }
    std::vector<std::string> kept;
    Result removed = owned::remove_files(inputs.old_folder, kept);
    done.note = removed.ok ? "the old game folder " + core::narrow(inputs.old_folder.wstring()) + " was removed"
                           : "the old game folder could not be removed: " + removed.detail;
    if (!kept.empty()) {
        done.note += " (" + std::to_string(kept.size()) + " files the launcher did not make stay there)";
    }
}

void work(const Inputs& inputs) {
    auto* done = new Done{inputs.name, inputs.folder};
    if (!inputs.old_folder.empty() && !game::running(inputs.old_folder).empty()) {
        done->result = Result::failure("game_running", "the game runs from " + core::narrow(inputs.old_folder.wstring()));
    } else {
        set_up(inputs, *done);
        if (done->result.ok) {
            remove_old(inputs, *done);
        }
    }
    deliver(inputs.window, WM_APP_JOB, done);
}

bool can_start() {
    return !app.game && app.job.empty() && !app.checking && !app.updating_launcher;
}

void begin(Inputs inputs) {
    app.job = inputs.name;
    app.cancel = false;
    app.problem.clear();
    app.phase = "working";
    ui::send_state();
    log_line("game folder: " + inputs.name + " " + core::narrow(inputs.folder.wstring()) + " from " +
             core::narrow(inputs.source.wstring()));
    inputs.window = app.window;
    std::thread([inputs] { work(inputs); }).detach();
}

std::string summary_text(const update::Summary& summary) {
    return std::to_string(summary.linked) + " linked, " + std::to_string(summary.copied) + " copied, " +
           std::to_string(summary.downloaded) + " downloaded, " + std::to_string(summary.written) + " written, " +
           std::to_string(summary.removed) + " removed";
}

}  // namespace

void start(const std::string& name) {
    if (!can_start() || app.folder.empty() || (name != "setup" && name != "update" && name != "repair")) {
        return;
    }
    Inputs inputs;
    inputs.name = name;
    inputs.source = app.source;
    inputs.folder = app.folder;
    inputs.list = app.list;
    begin(inputs);
}

void move_to(const fs::path& folder) {
    if (!can_start() || app.source.empty() || folder.empty() || folder == app.folder) {
        return;
    }
    Inputs inputs;
    inputs.name = "move";
    inputs.source = app.source;
    inputs.folder = folder;
    owned::Record record;
    inputs.old_folder = owned::read(app.folder, record) ? app.folder : fs::path();
    inputs.list = app.list;
    begin(inputs);
}

void cancel() {
    if (!app.job.empty()) {
        app.cancel = true;  // the worker stops at its next safe point and reports itself as stopped
    }
}

void apply(Done* done) {
    std::unique_ptr<Done> owner(done);
    app.job.clear();
    if (done->result.ok) {
        log_line("game folder: " + done->name + " done (" + summary_text(done->summary) + ")");
        // stored once it exists: an uninstall finds it even when Steam's copy is gone by then
        app.settings.install_path = core::narrow(done->folder.wstring());
        settings::save(app.settings);
    } else if (done->result.cancelled) {
        log_line("game folder: " + done->name + " stopped by the player; what is staged stays for the next run");
    } else {
        app.problem = done->result.problem;
        app.problem_count = done->result.count;
        app.problem_subject = done->result.subject;
        log_line("game folder: " + done->name + " failed (" + done->result.problem + "): " + done->result.detail);
    }
    if (!done->result.ok) {
        app.play_after_check = false;  // a Play that waited for this repair waits for the player again
    }
    for (const std::string& note : {done->summary.note, done->note}) {
        if (!note.empty()) {
            log_line("game folder: " + note);
        }
    }
    check::start();  // the same check as at start: the phase, then the runtime (written last, once all is in place)
}

void update_launcher() {
    if (app.game || app.updating_launcher || !app.job.empty() || !launcher_update_available()) {
        return;
    }
    app.updating_launcher = true;
    app.update_error.clear();
    ui::send_state();
    HWND window = app.window;
    release::Release target = app.release;
    log_line("launcher update to " + target.launcher_version + " from " + target.launcher_url);
    std::thread([window, target] {
        std::string error;
        release::install_launcher(target, error);
        deliver(window, WM_APP_UPDATED, new std::string(error));
    }).detach();
}

void apply_launcher_update(std::string* error) {
    std::unique_ptr<std::string> owner(error);
    app.updating_launcher = false;
    if (error->empty()) {
        log_line("launcher updated to " + app.release.launcher_version + ": the new one starts");
        DestroyWindow(app.window);  // the new launcher waits for this process, then takes over
        return;
    }
    log_line("launcher update failed: " + *error);
    app.update_error = "launcher: " + *error;
    ui::send_state();
}

}  // namespace jobs
