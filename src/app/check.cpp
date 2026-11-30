#include "check.h"

#include <atomic>
#include <ctime>
#include <memory>
#include <thread>

#include "../common.h"
#include "../core.h"
#include "account.h"
#include "disk.h"
#include "app_state.h"
#include "game.h"
#include "jobs.h"
#include "json.h"
#include "kept.h"
#include "net.h"
#include "network.h"
#include "owned.h"
#include "patches.h"
#include "phase.h"
#include "play.h"
#include "prepare.h"
#include "resources.h"
#include "ui_bridge.h"
#include "version.h"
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
    bool startable = false;              // the launcher's folder holds the 0.69d exe, the proxy and the original DLL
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
    std::vector<entries::Entry> entries;  // the release's ways into the server
    entries::Policy policy;
    bool probe_answered = false;         // the server said whether its ports answer the connection check ...
    bool probe = false;                  // ... and what it said (no answer: what it said last)
    reach::Report reach;                 // this check's measurement, the last one when it is still fresh, or none
    bool reach_ran = false;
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
    entries::Choice choice;         // launcher.cfg's `server =` and `entry =`
    bool reach_probe = false;       // what the server last said about its probe
    bool reach_again = false;       // "Check connection", or the last game's lobby did not open: measure whatever its age
    reach::Report reach;            // the last measurement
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
    std::string expected = release::expected_exe(found.release);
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
    bool folder_build = build == found.folder ? found.build_ok : game::build_ok(found.folder, expected);
    found.startable = found.pending.claimed && runtime_files::in_place(found.folder) && folder_build;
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
    // the release's kill switch: read from the list that verified now, or from the last one this PC kept
    found.config.features_off = found.release.valid ? release::features_off(found.release.body, LAUNCHER_VERSION)
                                                    : inputs.config.features_off;
    bool complete = found.listed && found.pending.files == 0 && found.pending.removals == 0;
    found.config.release = complete ? found.release.sequence : inputs.installed_release;
    bool verified_now = found.release.valid && !found.release.kept && !inputs.before_play;
    found.config.checked = verified_now ? static_cast<long long>(time(nullptr)) : inputs.checked;
    fs::path proof = settings::data_folder() / L"selftest.txt";
    found.outcome = prepare::runtime(found.folder, found.config, packages, resources::proxy_sha256(), proof);
    found.prepared = true;
    if (inputs.visual_patch && found.patch_problem.empty() && !found.outcome.packages) {
        found.patch_problem = found.outcome.problem.empty() ? "selftest" : found.outcome.problem;
        found.patch_note = found.outcome.note;
    }
}

// The release the check works with: the server's when it verifies (and it is kept), else the last one this PC kept.
release::Release usable_release(const std::string& server_json, long long newest_seen) {
    release::Release fresh = release::verify(server_json, newest_seen);
    if (fresh.valid) {
        kept::write(server_json);
        return fresh;
    }
    release::Release last = release::verify(kept::read(), newest_seen);
    if (!last.valid) {
        return fresh;  // with its reason for the log
    }
    last.kept = true;
    last.why = fresh.why;  // why the server's own was not taken: shown once in the log
    last.detail = fresh.detail;
    return last;
}

// Whether the entries are measured now: the server must answer the probe (a server without it would look blocked),
// and the last measurement must be too old, from another network or of other entries.
bool measure_now(const Inputs& inputs, const Found& found, const std::string& network_now) {
    if (!reach::wanted(found.entries, found.probe, entries::custom_server(inputs.choice, found.entries))) {
        return false;
    }
    bool same_entries = inputs.reach.entries.size() == found.entries.size();
    for (size_t index = 0; same_entries && index < found.entries.size(); index++) {
        same_entries = entries::server_of(inputs.reach.entries[index].entry) == entries::server_of(found.entries[index]);
    }
    long long now = static_cast<long long>(time(nullptr));
    return inputs.reach_again || !same_entries || !reach::fresh(inputs.reach, found.policy, now, network_now);
}

// The folder's part of the check: where the game is, what it lacks, and the runtime's proof.
void work_on_folder(const Inputs& inputs, Found* found) {
    locate(inputs, *found);
    if (!found->folder.empty()) {
        inspect_folder(inputs, *found);
        found->index = inputs.previous_index;
        fs::path art = found->pending.claimed ? found->folder : found->source;
        if (!found->index || inputs.previous_index_folder != art) {  // a new folder: index it once
            found->index = std::make_shared<archive::Index>();
            found->index->build(art);
        }
        // also on a folder with work left: Play stays open on it (phase.h), so its runtime is proven too; not while an
        // old game runs: the self-test would start a second copy beside it
        // and only with this launcher's own proxy in place: before its update the self-test would fail once for nothing
        bool proxy_current = runtime_files::proxy_current(found->folder, resources::proxy_sha256());
        if (found->startable && proxy_current && found->build_ok && !found->stuck && found->problem.empty()) {
            prepare_start(inputs, *found);
        }
    }
}

void work(const Inputs& inputs) {
    auto* found = new Found();
    found->server = inputs.before_play ? inputs.server : fetch_server(inputs.site, inputs.language);
    // verified again before Play too (no network): a refused release keeps its reason for the log
    found->release = usable_release(found->server, inputs.newest_seen);
    if (found->release.valid) {
        found->entries = entries::listed(found->release.body);
        found->policy = entries::policy(found->release.body);
    }
    long long probe = json::int_field(found->server, "reach_probe", -1);
    found->probe_answered = probe >= 0;
    found->probe = found->probe_answered ? probe >= 1 : inputs.reach_probe;
    std::string network_now = network::current();
    std::thread measuring;  // beside the folder's check: it costs the start no time of its own
    if (measure_now(inputs, *found, network_now)) {
        measuring = std::thread([found, network_now] {
            found->reach = reach::check(found->entries, found->policy);
            found->reach.network = network_now;
            found->reach_ran = true;
        });
    } else if (!found->entries.empty() && found->probe) {
        found->reach = inputs.reach;
    }
    work_on_folder(inputs, found);
    if (measuring.joinable()) {
        measuring.join();
    }
    deliver(inputs.window, WM_APP_CHECKED, found);
}

phase::Facts facts_of(const Found& found) {
    const update::Pending& pending = found.pending;
    phase::Facts facts;
    facts.game_running = app.game != nullptr;
    facts.folder_known = !found.folder.empty();
    facts.source_has_game = game::has_game(found.source);
    facts.busy = found.problem == "busy";
    facts.claimed = pending.claimed;
    facts.build_ok = found.build_ok;
    facts.stuck = found.stuck;
    facts.work_pending = pending.files > 0 || pending.removals > 0 || pending.record_stale;
    facts.startable = found.startable;
    return facts;
}

std::string pending_state(const update::Pending& pending) {
    return std::to_string(pending.files) + " " + std::to_string(pending.removals) + " " + pending.first;
}

// The measurement becomes the launcher's: the entry the next start goes through, the log's line and its table.
void take_connection(const Found& found) {
    app.entries = found.entries;
    app.check_policy = found.policy;
    if (found.probe_answered && app.settings.reach_probe != found.probe) {
        app.settings.reach_probe = found.probe;
        settings::save(app.settings);
    }
    long long now = static_cast<long long>(time(nullptr));
    reach::Trouble counted = reach::current_trouble(app.trouble, app.check_policy, now, found.reach.network);
    if (reach::all_in_trouble(found.reach, counted.entries)) {
        // every usable entry had its one try: back to the list's order, and the page says so
        log_line("connection: the game's lobby did not open through any entry although the check passes for each");
        app.connection_note = "lobby_failed_all";
        app.trouble = reach::Trouble();
        counted = reach::Trouble();
        app.settings.lobby_trouble.clear();
        settings::save(app.settings);
    }
    app.reach = found.reach;
    app.reach_chosen = reach::choose(app.reach, app.check_policy, fixed_entry(), counted.entries);
    if (!found.reach_ran) {
        return;
    }
    std::string code = reach::problem(app.reach, app.reach_chosen, !found.server.empty());
    log_line("connection check: " + reach::summary(app.reach, app.reach_chosen) +
             (code.empty() ? "" : "; problem " + code + " (" +
                                      reach::blocked_ports(app.reach.entries[app.reach_chosen], code) + ")"));
    fs::path file = settings::data_folder() / L"session" / L"connection.txt";
    disk::write_whole(file, reach::table(app.reach, app.reach_chosen));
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
    if (!app.job.empty()) {
        return;  // a job ends with a check of its own
    }
    if (app.checking.exchange(true)) {
        // one check at a time: what changed meanwhile (a setting) is checked right after this one
        app.check_queued = true;
        app.check_queued_mods = app.check_queued_mods || install_mods;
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
    inputs.choice = connection_choice();
    inputs.reach_probe = app.settings.reach_probe;
    inputs.reach_again = app.check_connection;
    inputs.reach = app.reach;
    app.check_connection = false;
    std::thread([inputs] { work(inputs); }).detach();
}

void apply(Found* found) {
    std::unique_ptr<Found> owner(found);
    app.checking = false;
    bool again = app.check_queued;
    bool again_mods = app.check_queued_mods;
    app.check_queued = false;
    app.check_queued_mods = false;
    app.source = found->source;
    app.folder = found->folder;
    app.build_ok = found->build_ok;
    app.pending = found->pending;
    app.list = found->list;
    if (!found->problem.empty()) {
        app.problem = found->problem;  // a job's failure stays shown until the next job or start
    } else if (app.problem == "busy") {
        app.problem.clear();  // the other launcher is done with the folder
    }
    app.verified = found->listed ? "full" : "partial";
    bool own_release = found->release.valid && !found->release.kept;  // the server's, verified now
    app.verified_reason = found->listed                      ? ""
                          : found->server.empty()            ? "offline"
                          : !own_release                     ? "refused"
                          : found->release.files_url.empty() ? "no_list"
                                                             : "list_failed";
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
    take_connection(*found);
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
    // what changed since the last look is repaired at once (a broken link, a Steam update, a new release), once per
    // launcher start for the same work and never after a failure the page shows; a first setup waits for the player,
    // and so does a folder Steam moved away from (rebuild or keep: the player's choice)
    bool asked = app.start_job_after_check;
    app.start_job_after_check = false;
    phase::Facts facts = facts_of(*found);
    facts.may_repair = phase::may_start_by_itself(asked, !app.problem.empty(), found->pending.source_moved,
                                                  launcher_update_available());
    app.phase = phase::of(facts);
    if (app.phase == "update" && !asked && !app.repairs.allow(pending_state(found->pending))) {
        facts.may_repair = false;
        app.phase = phase::of(facts);
    }
    ui::send_state();
    ui::send_server();
    account::refresh_profile();
    if ((asked && app.phase == "setup") || (facts.may_repair && app.phase == "update")) {
        jobs::start(app.phase);
    } else if (app.play_after_check) {
        app.play_after_check = false;
        if (app.phase == "ready") {
            play::launch();
        }
    } else if (again) {
        start(again_mods);  // a job started above ends with a check anyway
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
