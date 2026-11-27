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
    if (!found.valid) {
        std::string refusal = found.why + ": " + found.detail;
        if (!server_json.empty() && refusal != app.release_refused) {  // no answer is no refusal
            log_line("launcher.json: signed release refused (" + refusal + ")");
            app.release_refused = refusal;
        }
        return;
    }
    app.release_refused.clear();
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
    std::string update = "{\"checked_online\":" + std::string(flag(app.checked_online)) +
                         ",\"signed\":" + flag(app.release.valid) + ",\"launcher\":" + launcher +
                         ",\"mods\":" + mods + ",\"error\":" + json::quote(app.update_error) + "}";
    std::string options = "{\"voice\":" + json::quote(app.settings.voice) + ",\"hide\":" + flag(app.settings.hide) +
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
           ",\"art\":" + flag(app.index && !app.index->empty()) + "}";
}

runtime_files::Config start_config() {
    runtime_files::Config config;
    config.server = app.settings.server;
    bool automatic = app.settings.voice == "auto" || app.settings.voice.empty();
    config.localization = automatic ? core::language_of(app.source / L"launcher.cfg") : app.settings.voice;
    wchar_t exe[MAX_PATH * 4] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH * 4);
    config.launcher = exe;
    config.log = settings::data_folder() / L"session" / L"hook.log";
    config.release = app.settings.installed_release;
    config.checked = app.settings.checked;
    return config;
}

fs::path logs_folder() {
    fs::path folder = settings::data_folder() / L"logs";
    std::error_code ignored;
    fs::create_directories(folder, ignored);
    return folder;
}
