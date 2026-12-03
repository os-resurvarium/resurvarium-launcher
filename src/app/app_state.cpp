#include "app_state.h"

#include <ctime>
#include <fstream>
#include <mutex>

#include "../core.h"
#include "endpoints.h"
#include "json.h"
#include "version.h"

namespace fs = std::filesystem;

App app;

namespace {

const char* flag(bool value) {
    return value ? "true" : "false";
}

std::string path_text(const fs::path& path) {
    return json::quote(core::narrow(path.wstring()));
}

}  // namespace

void log_line(const std::string& text) {
    static std::mutex writing;  // the window's thread and the Discord thread both log
    std::lock_guard<std::mutex> guard(writing);
    fs::path folder = settings::data_folder() / L"session";
    std::error_code ignored;
    fs::create_directories(folder, ignored);
    std::time_t now = std::time(nullptr);
    std::tm local = {};
    localtime_s(&local, &now);
    char stamp[32] = {};
    std::strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", &local);
    std::ofstream(folder / L"launcher.log", std::ios::binary | std::ios::app)
        << stamp << " " LAUNCHER_VERSION " " << text << "\r\n";
}

std::string ui_language() {
    if (!app.settings.ui_lang.empty()) {
        return app.settings.ui_lang;
    }
    LANGID language = PRIMARYLANGID(GetUserDefaultUILanguage());
    return language == LANG_RUSSIAN ? "ru" : language == LANG_UKRAINIAN ? "uk" : "en";
}

bool launcher_update_available() {
    return app.release.valid && release::older(LAUNCHER_VERSION, app.release.launcher_version);
}

void take_release(const release::Release& found, const std::string& server_json) {
    // the server's own release was not taken: none usable at all, or the last accepted one stands in for it
    if (!found.valid || found.kept) {
        std::string refusal = found.why + ": " + found.detail;
        if (!server_json.empty() && refusal != app.release_refused) {  // no answer is no refusal
            log_line("launcher.json: signed release refused (" + refusal + ")" +
                     (found.kept ? "; the last accepted release stays in force" : ""));
            app.release_refused = refusal;
        }
    } else {
        app.release_refused.clear();
    }
    if (!found.valid) {
        return;
    }
    bool newer_version = found.launcher_version != app.release.launcher_version;
    app.release = found;
    if (found.sequence > app.settings.release_sequence) {
        app.settings.release_sequence = found.sequence;  // from now on an older signed manifest is refused
        settings::save(app.settings);
    }
    if (newer_version && launcher_update_available()) {
        log_line("launcher update available: " + found.launcher_version);
    }
}

std::string state_json() {
    const update::Pending& pending = app.pending;
    std::string game = "{\"path\":" + path_text(app.folder) + ",\"source\":" + path_text(app.source) +
                       ",\"build_ok\":" + flag(app.build_ok) + ",\"installed\":" + flag(pending.claimed) + "}";
    std::string setup = "{\"files\":" + std::to_string(pending.files) + ",\"removals\":" +
                        std::to_string(pending.removals) + ",\"download_bytes\":" +
                        std::to_string(pending.download_bytes) + ",\"copy_bytes\":" +
                        std::to_string(pending.copy_bytes) + ",\"free_bytes\":" +
                        std::to_string(pending.free_bytes) + ",\"linked\":" + flag(pending.linked) + "}";
    std::string launcher = "{\"available\":" + std::string(flag(launcher_update_available())) +
                           ",\"version\":" + json::quote(app.release.launcher_version) +
                           ",\"busy\":" + flag(app.updating_launcher) + "}";
    std::string mods = "{\"available\":" + std::string(flag(app.mods_update && app.settings.visual_patch)) +
                       ",\"busy\":" + flag(app.installing_mods) + "}";
    std::string verified = "{\"level\":" + json::quote(app.verified) + ",\"reason\":" +
                           json::quote(app.verified_reason) + ",\"online\":" +
                           flag(app.checked_online && !app.release.kept) + ",\"checked\":" +
                           std::to_string(app.settings.checked) + "}";
    std::string about = "{\"count\":" + std::to_string(app.problem_count) + ",\"file\":" +
                        json::quote(app.problem_subject) + ",\"reason\":" + json::quote(app.problem_reason) + "}";
    std::string update = "{\"checked_online\":" + std::string(flag(app.checked_online)) +
                         ",\"signed\":" + flag(app.release.valid) + ",\"launcher\":" + launcher +
                         ",\"mods\":" + mods + ",\"error\":" + json::quote(app.update_error) + "}";
    std::string options = "{\"voice\":" + json::quote(app.settings.voice) + ",\"hide\":" + flag(app.settings.hide) +
                          ",\"steam\":" + flag(app.settings.steam) +
                          ",\"steam_available\":" + flag(app.steam_available) +
                          ",\"steam_busy\":" + flag(app.steam_busy) +
                          ",\"steam_error\":" + json::quote(app.steam_error) +
                          ",\"started_by_steam\":" + flag(app.started_by_steam) +
                          ",\"visual_patch\":" + flag(app.settings.visual_patch) +
                          ",\"ui_lang\":" + json::quote(ui_language()) + "}";
    std::string moved = "{\"moved\":" + std::string(flag(pending.source_moved || pending.source_gone)) +
                        ",\"rebuild\":" + flag(pending.source_moved) +
                        ",\"from\":" + path_text(pending.recorded_source) +
                        ",\"own_bytes\":" + std::to_string(pending.own_bytes) + "}";
    std::string patch = "{\"active\":" + std::string(flag(app.patched)) + ",\"problem\":" +
                        json::quote(app.patch_problem) + ",\"checking\":" + flag(app.checking) + "}";
    std::string site = app.settings.site.empty() ? "" : "https://" + app.settings.site;
    std::string links = "{\"site\":" + json::quote(site) + ",\"community\":" + json::quote(COMMUNITY_URL) + "}";
    return "{\"type\":\"state\",\"version\":" + json::quote(LAUNCHER_VERSION) + ",\"phase\":" +
           json::quote(app.phase) + ",\"problem\":" + json::quote(app.problem) + ",\"job\":" + json::quote(app.job) +
           ",\"game\":" + game + ",\"setup\":" + setup + ",\"update\":" + update + ",\"settings\":" + options +
           ",\"patch\":" + patch + ",\"links\":" + links + ",\"source\":" + moved +
           ",\"connection\":" + connection_json() + ",\"verified\":" + verified + ",\"problem_info\":" + about +
           ",\"art\":" + flag(app.index && !app.index->empty()) + ",\"install\":" + json::quote(app.install_problem) +
           "}";
}

entries::Choice connection_choice() {
    entries::Choice choice;
    choice.server = app.settings.server;
    choice.default_server = DEFAULT_SERVER;
    choice.entry = app.settings.entry;
    return choice;
}

// The connection check's choice, or empty when no check ran (no entries, or a server that answers none).
std::string measured_entry() {
    bool measured = app.reach_chosen >= 0 && app.reach_chosen < static_cast<int>(app.reach.entries.size());
    return measured ? app.reach.entries[app.reach_chosen].entry.name : std::string();
}

std::string fixed_entry() {
    return entries::fixed_entry(connection_choice(), app.entries);
}

std::string play_entry() {
    return entries::start_entry(connection_choice(), app.entries, measured_entry());
}

std::string play_server() {
    return entries::start_server(connection_choice(), app.entries, measured_entry());
}

std::string connection_json() {
    std::string names;
    for (const entries::Entry& entry : app.entries) {
        names += (names.empty() ? "" : ",") + json::quote(entry.name);
    }
    bool custom = entries::custom_server(connection_choice(), app.entries);
    std::string fixed = fixed_entry();
    std::string next = play_entry();
    return "{\"names\":[" + names + "],\"setting\":" + json::quote(fixed.empty() ? "auto" : fixed) +
           ",\"custom\":" + flag(custom) + ",\"note\":" + json::quote(app.connection_note) +
           ",\"note_entry\":" + json::quote(app.note_entry) + ",\"next\":" + json::quote(next) +
           ",\"result\":" + reach::to_json(app.reach, app.reach_chosen, app.checked_online) + "}";
}

runtime_files::Config start_config() {
    runtime_files::Config config;
    config.server = play_server();
    bool automatic = app.settings.voice == "auto" || app.settings.voice.empty();
    config.localization = automatic ? core::language_of(app.source / L"launcher.cfg") : app.settings.voice;
    wchar_t exe[MAX_PATH * 4] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 4);
    config.launcher = exe;
    config.log = settings::data_folder() / L"session" / L"hook.log";
    config.release = app.settings.installed_release;
    config.checked = app.settings.checked;
    config.features_off = app.runtime.features_off;  // what the last check read from the release
    config.steam = app.settings.steam;
    config.match_cost = runtime_files::checked_match_cost(json::string_field(app.server, "match_cost"));
    return config;
}

fs::path logs_folder() {
    fs::path folder = settings::data_folder() / L"logs";
    std::error_code ignored;
    fs::create_directories(folder, ignored);
    return folder;
}
