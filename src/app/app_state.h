// The launcher's one mutable state, owned by the window's thread: workers get copies and post results back.
#pragma once
#include <windows.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

#include "archive.h"
#include "file_list.h"
#include "release.h"
#include "runtime_files.h"
#include "settings.h"
#include "update.h"

// phase: checking no_game wrong_build setup update working ready running stuck (ui/app/page/phases.js)
struct App {
    HINSTANCE instance = nullptr;
    HWND window = nullptr;
    settings::Settings settings;
    std::string phase = "checking";

    std::filesystem::path source;    // Steam's copy (or one the player chose); empty: none found
    std::filesystem::path folder;
    bool build_ok = false;           // the source is the 0.69d build
    update::Pending pending;         // what the folder still needs (the last check)
    file_list::List list;            // the signed list of the last check (empty base: none)
    std::string problem;             // a code the page explains
    HANDLE game = nullptr;
    std::atomic<bool> checking{false};

    std::string job;                 // setup update repair move; empty: none runs
    std::atomic<bool> cancel{false};
    bool start_job_after_check = false;  // Set up / Update pressed: the next check's result starts the job
    bool play_after_check = false;       // Play pressed: a quick check (and a repair if needed) first, then the game

    bool runtime_ready = false;
    bool patched = false;
    std::string patch_problem;       // why not, when the player asked for them
    runtime_files::Config runtime;   // the config the last self-test passed
    bool mods_update = false;        // newer client mods than the installed ones (installed on Update)
    bool installing_mods = false;

    release::Release release;
    std::string release_refused;     // so each new refusal is logged only once
    bool updating_launcher = false;
    std::string update_error;
    bool checked_online = false;
    std::string server;              // launcher.json, or empty

    std::shared_ptr<archive::Index> index;
    std::filesystem::path index_folder;

    std::string profile;             // the card (the server's JSON) or empty
    std::string account_error;       // why the player is signed out: password limit banned expired server
    bool signing_in = false;
    std::string join_secret;         // kept until the server has sent the invitation
    ULONGLONG join_until = 0;
};

extern App app;

// One line in session\launcher.log, which goes into every log zip for support.
void log_line(const std::string& text);

std::string ui_language();

bool launcher_update_available();

void take_release(const release::Release& found, const std::string& server_json);

std::string state_json();

runtime_files::Config start_config();

std::filesystem::path logs_folder();
