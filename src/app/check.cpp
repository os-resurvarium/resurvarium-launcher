#include "check.h"

#include <atomic>
#include <ctime>
#include <memory>
#include <thread>

#include "../common.h"
#include "../core.h"
#include "account.h"
#include "app_state.h"
#include "game.h"
#include "jobs.h"
#include "json.h"
#include "net.h"
#include "owned.h"
#include "patches.h"
#include "play.h"
#include "prepare.h"
#include "resources.h"
#include "ui_bridge.h"
#include "window.h"

namespace fs = std::filesystem;

namespace check {

// Found off the window's thread: hashing and the network take a moment.
struct Found {
    std::string server;                  // launcher.json or empty
    release::Release release;
    fs::path source;
    fs::path folder;
    bool build_ok = false;
    bool stuck = false;                  // an earlier game from the launcher's folder still runs
    bool listed = false;                 // compared with a signed file list
    file_list::List list;
    update::Pending pending;
    std::string problem;
    std::string note;                    // for the launcher's log
    std::shared_ptr<archive::Index> index;
    bool prepared = false;
    prepare::Outcome outcome;
    runtime_files::Config config;
    bool mods_update = false;
    std::string patch_problem;
    std::string patch_note;
};

namespace {

// Copied on the window's thread.
struct Inputs {
    std::string site;
    std::string language;
    std::string configured_source;
    std::string configured_folder;
    long long newest_seen = 0;
    long long installed_release = 0;
    long long checked = 0;
    bool visual_patch = false;
    bool install_mods = false;
    // right before Play: the server's answer and list of the last check are used again, nothing waits for the network
    bool before_play = false;
    std::string server;
    file_list::List list;
    runtime_files::Config config;
    std::shared_ptr<archive::Index> previous_index;
    fs::path previous_index_folder;
    HWND window = nullptr;
};

// A folder of ours whose source is gone (Steam's copy uninstalled) still plays from its own files.
void locate(const Inputs& inputs, Found& found) {
    found.source = game::find(inputs.configured_source);
    found.folder = !inputs.configured_folder.empty() ? fs::u8path(inputs.configured_folder)
                   : found.source.empty()             ? fs::path()
                                                      : owned::default_folder(found.source);
    owned::Record record;
    if (found.source.empty() && !found.folder.empty() && owned::read(found.folder, record)) {
        found.source = record.source;
    }
}

void inspect_folder(const Inputs& inputs, Found& found) {
    std::string expected = found.release.valid ? found.release.exe_sha256
                                               : json::string_field(found.server, "exe_sha256", KNOWN_EXE_SHA256);
    if (inputs.before_play) {
        found.list = inputs.list;
        found.listed = !found.list.base.empty();
    } else if (found.release.valid && !found.release.files_url.empty()) {
        found.listed = files::fetch(found.release, found.list, found.note);
    }
    update::Request request;
    request.source = found.source;
    request.folder = found.folder;
    request.list = found.listed ? &found.list : nullptr;
    request.extras = runtime_files::extras(resources::proxy());
    files::Hashes hashes(settings::data_folder() / L"file_hashes.txt");
    std::atomic<bool> never{false};
    Result inspected = update::inspect(request, hashes, progress_reporter(inputs.window), never, found.pending);
    if (!inspected.ok) {
        found.problem = inspected.problem;
        found.note = inspected.detail;
    }
    // the build that will run: the launcher's folder once complete, else the source it is made from
    fs::path build = found.pending.claimed && found.pending.files == 0 ? found.folder : found.source;
    found.build_ok = game::has_game(build) && game::build_ok(build, expected);
    found.stuck = !game::running(found.folder).empty();
}

void prepare_start(const Inputs& inputs, Found& found) {
    std::vector<fs::path> packages;
    if (inputs.visual_patch) {
        // packages only from the signed release: an unsigned list is never downloaded
        std::string manifest = found.release.valid ? found.release.body : "";
        patches::prepare(manifest, inputs.install_mods, found.mods_update, packages, found.patch_problem,
                         found.patch_note);
        if (found.patch_problem == "no_packages" && !found.server.empty() && !found.release.valid) {
            found.patch_problem = "release";  // the server answered, but its release did not verify
            found.patch_note = "no patch packages yet: the server's release was refused (" + found.release.why + ": " +
                               found.release.detail + ")";
        }
    }
    found.config = inputs.config;
    bool complete = found.listed && found.pending.files == 0 && found.pending.removals == 0;
    found.config.release = complete ? found.release.sequence : inputs.installed_release;
    bool verified_now = found.release.valid && !inputs.before_play;
    found.config.checked = verified_now ? static_cast<long long>(time(nullptr)) : inputs.checked;
    fs::path proof = settings::data_folder() / L"selftest.txt";
    found.outcome = prepare::runtime(found.folder, found.config, packages, resources::proxy_sha256(), proof);
    found.prepared = true;
    if (inputs.visual_patch && found.patch_problem.empty() && !found.outcome.packages) {
        found.patch_problem = found.outcome.problem.empty() ? "selftest" : found.outcome.problem;
        found.patch_note = found.outcome.note;
    }
}

void work(const Inputs& inputs) {
    auto* found = new Found();
    found->server = inputs.before_play ? inputs.server : fetch_server(inputs.site, inputs.language);
    // verified again before Play too (no network): a refused release keeps its reason for the log
    found->release = release::verify(found->server, inputs.newest_seen);
    locate(inputs, *found);
    if (!found->folder.empty()) {
        inspect_folder(inputs, *found);
        found->index = inputs.previous_index;
        fs::path art = found->pending.claimed ? found->folder : found->source;
        if (!found->index || inputs.previous_index_folder != art) {  // a new folder: index it once
            found->index = std::make_shared<archive::Index>();
            found->index->build(art);
        }
        bool complete = found->pending.claimed && found->pending.files == 0 && found->pending.removals == 0;
        // not while an old game runs: the self-test would start a second copy beside it
        if (complete && found->build_ok && !found->stuck && found->problem.empty()) {
            prepare_start(inputs, *found);
        }
    }
    deliver(inputs.window, WM_APP_CHECKED, found);
}

std::string phase_of(const Found& found) {
    if (app.game) {
        return "running";
    }
    bool claimed = found.pending.claimed;
    if (found.folder.empty() || (!game::has_game(found.source) && !claimed)) {
        return "no_game";
    }
    if (!found.build_ok) {
        return "wrong_build";
    }
    if (found.stuck) {
        return "stuck";
    }
    if (!claimed) {
        return "setup";
    }
    const update::Pending& pending = found.pending;
    return pending.files > 0 || pending.removals > 0 || pending.record_stale ? "update" : "ready";
}

void log_outcome(const Found& found) {
    if (!found.note.empty()) {
        log_line("game folder: " + found.note);
    }
    if (!found.patch_note.empty()) {
        log_line("visual patch not applied (" + found.patch_problem + "): " + found.patch_note);
    }
    if (found.prepared && !found.outcome.runtime) {
        log_line("the runtime is not used, the plain game starts: " + found.outcome.note);
    } else if (found.prepared && !found.outcome.note.empty()) {
        log_line("runtime: " + found.outcome.note);
    }
}

}  // namespace

std::string fetch_server(const std::string& site, const std::string& language) {
    int status = 0;
    std::string body = net::get(core::widen(site), L"/launcher.json?lang=" + core::widen(language), status);
    return status == 200 && !body.empty() && body[0] == '{' ? body : std::string();
}

void start(bool install_mods) {
    if (!app.job.empty() || app.checking.exchange(true)) {
        return;
    }
    app.installing_mods = install_mods;
    if (install_mods) {
        app.update_error.clear();
    }
    app.phase = app.game ? "running" : "checking";
    ui::send_state();
    Inputs inputs;
    inputs.site = app.settings.site;
    inputs.language = ui_language();
    inputs.configured_source = app.settings.game_path;
    inputs.configured_folder = app.settings.install_path;
    inputs.newest_seen = app.settings.release_sequence;
    inputs.installed_release = app.settings.installed_release;
    inputs.checked = app.settings.checked;
    inputs.visual_patch = app.settings.visual_patch;
    inputs.install_mods = install_mods;
    inputs.before_play = app.play_after_check;
    inputs.server = app.server;
    inputs.list = app.list;
    inputs.config = start_config();
    inputs.previous_index = app.index;
    inputs.previous_index_folder = app.index_folder;
    inputs.window = app.window;
    std::thread([inputs] { work(inputs); }).detach();
}

void apply(Found* found) {
    std::unique_ptr<Found> owner(found);
    app.checking = false;
    app.source = found->source;
    app.folder = found->folder;
    app.build_ok = found->build_ok;
    app.pending = found->pending;
    app.list = found->list;
    if (!found->problem.empty()) {
        app.problem = found->problem;  // a job's failure stays shown until the next job or start
    }
    app.index = found->index;
    app.index_folder = found->index ? (found->pending.claimed ? found->folder : found->source) : fs::path();
    if (!app.game) {  // a game started meanwhile keeps what it started with
        app.runtime_ready = found->prepared && found->outcome.runtime;
        app.patched = found->prepared && found->outcome.packages;
        app.runtime = found->config;
        app.patch_problem = found->patch_problem;
        app.mods_update = found->mods_update;
    }
    if (app.installing_mods && !found->patch_problem.empty() && found->patch_problem != "stuck") {
        app.update_error = "mods: " + found->patch_problem;
    }
    app.installing_mods = false;
    take_release(found->release, found->server);
    log_outcome(*found);
    app.checked_online = !found->server.empty();
    if (app.checked_online) {
        app.server = found->server;
    }
    if (found->prepared) {
        app.settings.installed_release = found->config.release;
        app.settings.checked = found->config.checked;
        settings::save(app.settings);
    }
    app.phase = phase_of(*found);
    bool asked = app.start_job_after_check;
    app.start_job_after_check = false;
    ui::send_state();
    ui::send_server();
    account::refresh_profile();
    // what changed since the last look is repaired at once (a broken link, a Steam update, a new release); a first
    // setup waits for the player, and so does a folder Steam moved away from (rebuild or keep: the player's choice)
    bool moved_away = app.pending.source_moved;
    bool repair = app.phase == "update" && app.problem.empty() && !moved_away;
    if ((asked && app.phase == "setup") || ((asked || repair) && app.phase == "update")) {
        jobs::start(app.phase);
    } else if (app.play_after_check) {
        app.play_after_check = false;
        if (app.phase == "ready") {
            play::launch();
        }
    }
}

void refresh_server() {
    std::string site = app.settings.site;
    std::string language = ui_language();
    HWND window = app.window;
    std::thread([site, language, window] {
        deliver(window, WM_APP_SERVER, new std::string(fetch_server(site, language)));
    }).detach();
}

}  // namespace check
