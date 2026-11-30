#include "jobs.h"

#include <memory>
#include <thread>

#include "../core.h"
#include "app_state.h"
#include "check.h"
#include "game.h"
#include "owned.h"
#include "relocation.h"
#include "resources.h"
#include "runtime_files.h"
#include "ui_bridge.h"
#include "window.h"

namespace fs = std::filesystem;

namespace jobs {

struct Done {
    std::string name;
    fs::path folder;  // a move: the new folder
    fs::path old_folder;  // a move: the folder the game folder was in
    Result result;
    update::Summary summary;
    std::string note;  // what a move's cleanup did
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

// The old folder of a move goes once the new one stands and the setting points at it; what the player put there stays.
std::string remove_old(const fs::path& old_folder) {
    owned::Record record;
    if (old_folder.empty() || !owned::read(old_folder, record)) {
        return "";
    }
    std::vector<std::string> kept;
    Result removed = owned::remove_files(old_folder, kept);
    std::string note = removed.ok ? "the old game folder " + core::narrow(old_folder.wstring()) + " was removed"
                                  : "the old game folder could not be removed: " + removed.detail;
    if (!kept.empty()) {
        note += " (" + std::to_string(kept.size()) + " files the launcher did not make stay there)";
    }
    return note;
}

// A target whose move failed or was stopped: what the launcher made there goes, the old folder was never touched.
std::string discard_target(const fs::path& target) {
    Result discarded = relocation::discard(target);
    return discarded.ok ? "the unfinished game folder " + core::narrow(target.wstring()) + " was removed"
                        : "the unfinished game folder " + core::narrow(target.wstring()) +
                              " could not be removed: " + discarded.detail;
}

void work(const Inputs& inputs) {
    auto* done = new Done{inputs.name, inputs.folder, inputs.old_folder};
    if (!inputs.old_folder.empty() && !game::running(inputs.old_folder).empty()) {
        done->result = Result::failure("game_running", "the game runs from " + core::narrow(inputs.old_folder.wstring()));
    } else {
        set_up(inputs, *done);
    }
    deliver(inputs.window, WM_APP_JOB, done);
}

// The second half of a move, after the window's thread has moved the setting (success) or kept it (failure): the
// folder that is no longer wanted goes. The job stays "move" meanwhile, so nothing else starts.
void clean_up_move(const fs::path& unwanted, bool old_folder, HWND window) {
    std::thread([unwanted, old_folder, window] {
        auto* done = new Done{"move_cleanup", unwanted};
        deliver(window, WM_APP_PROGRESS, new std::string("{\"type\":\"progress\",\"stage\":\"removing\",\"done\":0,\"total\":0}"));
        done->note = old_folder ? remove_old(unwanted) : discard_target(unwanted);
        deliver(window, WM_APP_JOB, done);
    }).detach();
}

void forget_move() {
    app.settings.move_to.clear();
    app.settings.move_from.clear();
    settings::save(app.settings);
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
    std::string taken = summary.taken_out || summary.left
                            ? std::to_string(summary.taken_out) + " taken out, " + std::to_string(summary.left) + " left, "
                            : "";
    return taken + std::to_string(summary.linked) + " linked, " + std::to_string(summary.copied) + " copied, " +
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

namespace {

// The plan for one target: the places first, then the same count the setup itself makes.
relocation::Plan plan_for(const fs::path& target) {
    relocation::Plan plan;
    plan.target = target;
    plan.refusal = relocation::refusal(plan.target, app.folder, app.source);
    if (!plan.refusal.empty()) {
        return plan;
    }
    // what is copied or downloaded there, and what is linked
    update::Request request;
    request.source = app.source;
    request.folder = plan.target;
    request.list = app.list.base.empty() ? nullptr : &app.list;
    request.extras = runtime_files::extras(resources::proxy());
    files::Hashes hashes(settings::data_folder() / L"file_hashes.txt");
    std::atomic<bool> never{false};
    update::Pending pending;
    update::inspect(request, hashes, [](const char*, long long, long long) {}, never, pending);
    plan.linked = pending.linked;
    plan.copy_bytes = pending.copy_bytes + pending.download_bytes;
    plan.needed_bytes = relocation::needed(plan.copy_bytes);
    plan.free_bytes = pending.free_bytes;
    if (!relocation::fits(plan.copy_bytes, plan.free_bytes)) {
        plan.refusal = "space";
    }
    return plan;
}

}  // namespace

relocation::Plan plan_move_to(const fs::path& target) {
    relocation::Plan plan = plan_for(target);
    app.planned_move = plan.refusal.empty() ? plan.target : fs::path();
    return plan;
}

relocation::Plan plan_move(const fs::path& chosen) {
    std::error_code error;
    bool empty = fs::is_empty(chosen, error) && !error;
    return plan_move_to(relocation::target_of(chosen, empty));
}

void confirm_move() {
    fs::path target = app.planned_move;
    app.planned_move.clear();
    if (!can_start() || app.source.empty() || target.empty()) {
        return;
    }
    // made again: the folders or the free space may have changed while the question stood
    relocation::Plan plan = plan_for(target);
    if (!plan.refusal.empty()) {
        log_line("game folder: move to " + core::narrow(target.wstring()) + " not started (" + plan.refusal + ")");
        return;
    }
    Inputs inputs;
    inputs.name = "move";
    inputs.source = app.source;
    inputs.folder = target;
    owned::Record record;
    inputs.old_folder = owned::read(app.folder, record) ? app.folder : fs::path();
    inputs.list = app.list;
    // remembered before the first byte is written: a crash from here on is cleaned up at the next start
    app.settings.move_to = core::narrow(target.wstring());
    settings::save(app.settings);
    begin(inputs);
}

void recover_move() {
    if (app.settings.move_to.empty() && app.settings.move_from.empty()) {
        return;
    }
    fs::path target = fs::u8path(app.settings.move_to);
    fs::path old_folder = fs::u8path(app.settings.move_from);
    fs::path current = fs::u8path(app.settings.install_path);
    // the setting never pointed at an unfinished target, and it left the old folder only once the new one stood
    if (!target.empty() && !relocation::within(target, current) && !relocation::within(current, target)) {
        log_line("game folder: a move to " + core::narrow(target.wstring()) + " did not end: " + discard_target(target));
    }
    if (!old_folder.empty() && !relocation::within(old_folder, current) && !relocation::within(current, old_folder)) {
        std::string note = remove_old(old_folder);
        log_line("game folder: a move's cleanup did not end: " + (note.empty() ? "nothing was left to remove" : note));
    }
    forget_move();
}

void cancel() {
    if (!app.job.empty()) {
        app.cancel = true;  // the worker stops at its next safe point and reports itself as stopped
    }
}

namespace {

// A move's first half is over. Built: the setting moves to the new folder (saved before anything of the old one is
// touched), then the old folder goes. Failed or stopped: the setting stays, and the unfinished target goes.
void apply_move(const Done& done) {
    if (done.result.ok) {
        log_line("game folder: move done (" + summary_text(done.summary) + ")");
        app.settings.install_path = core::narrow(done.folder.wstring());
        app.settings.move_to.clear();
        app.settings.move_from = core::narrow(done.old_folder.wstring());
        settings::save(app.settings);
        app.folder = done.folder;
        clean_up_move(done.old_folder, true, app.window);
        return;
    }
    if (done.result.cancelled) {
        log_line("game folder: move stopped by the player; the game folder stays where it was");
    } else {
        app.problem = done.result.problem;
        app.problem_count = done.result.count;
        app.problem_subject = done.result.subject;
        app.problem_reason = done.result.reason;
        log_line("game folder: move failed (" + done.result.problem + "): " + done.result.detail);
    }
    clean_up_move(done.folder, false, app.window);
}

}  // namespace

void apply(Done* done) {
    std::unique_ptr<Done> owner(done);
    if (done->name == "move") {
        apply_move(*done);  // the job goes on with the cleanup
        return;
    }
    app.job.clear();
    if (app.restart_after_job) {
        log_line("game folder: " + done->name + " ended (" + (done->result.ok ? "done" : "not done") +
                 "): the updated launcher starts");
        DestroyWindow(app.window);  // the new launcher waits for this process, then takes over
        return;
    }
    if (done->name == "move_cleanup") {
        forget_move();
        if (!done->note.empty()) {
            log_line("game folder: " + done->note);
        }
        check::start();
        return;
    }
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
        app.problem_reason = done->result.reason;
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

// Also while a game-folder job runs: the new launcher is downloaded meanwhile and takes over once the job is done.
void update_launcher() {
    if (app.game || app.updating_launcher || !launcher_update_available()) {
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
    if (error->empty() && !app.job.empty()) {
        log_line("launcher updated to " + app.release.launcher_version + ": the new one starts once the " + app.job +
                 " of the game folder is done");
        app.restart_after_job = true;  // a swap or a move is never cut short
        ui::send_state();
        return;
    }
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
