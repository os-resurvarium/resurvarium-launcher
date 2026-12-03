// The launcher's one mutable state, owned by the window's thread: workers get copies and post results back.
#pragma once
#include <windows.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>

#include "archive.h"
#include "entries.h"
#include "file_list.h"
#include "phase.h"
#include "reach.h"
#include "release.h"
#include "runtime_files.h"
#include "settings.h"
#include "update.h"

// phase: checking no_game busy wrong_build setup update working ready running stuck (ui/app/page/phases.js)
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
    int problem_count = 0;           // how many game files it is about
    std::string problem_subject;     // the first of them
    std::string problem_reason;      // why a write failed, in a word (disk.h write_reason)
    // What the last check compared: "full" = every game file against a signed file list; "partial" = only the game
    // program and the launcher's own files, with the reason no list was used: offline refused no_list list_failed
    std::string verified = "partial";
    std::string verified_reason = "offline";
    HANDLE game = nullptr;
    std::atomic<bool> checking{false};

    std::string job;                 // setup update repair move; empty: none runs
    std::filesystem::path planned_move;  // the place the page was asked about: a confirmed move goes there, nowhere else
    std::atomic<bool> cancel{false};
    bool start_job_after_check = false;  // Set up / Update pressed: the next check's result starts the job
    bool play_after_check = false;       // Play pressed: a quick check (and a repair if needed) first, then the game
    bool check_queued = false;           // a check asked for while one ran (a setting changed): it runs right after
    bool check_queued_mods = false;      // ... and installs the mods
    phase::Repairs repairs;              // the work an automatic repair started for, this launcher start

    bool runtime_ready = false;
    bool patched = false;
    std::string patch_problem;       // why not, when the player asked for them
    runtime_files::Config runtime;   // the config the last self-test passed
    bool mods_update = false;        // newer client mods than the installed ones (installed on Update)
    bool installing_mods = false;

    release::Release release;
    std::string release_refused;     // so each new refusal is logged only once
    bool updating_launcher = false;
    bool restart_after_job = false;  // the new launcher is in place and takes over once the game-folder job ends
    std::string install_problem;     // no_place failed: the launcher runs where it was started (the page says so)
    std::string update_error;
    bool checked_online = false;
    std::string server;              // launcher.json, or empty

    std::vector<entries::Entry> entries;  // the release's ways into the server; empty: the build's server, unchecked
    entries::Policy check_policy;
    reach::Report reach;                  // the last connection check (when 0: none)
    int reach_chosen = -1;                // the entry of `reach` the game starts through
    reach::Trouble trouble;               // entries whose lobby did not open although the check had passed
    std::string connection_note;          // lobby_failed lobby_failed_all: what the last start showed (the page says it)
    std::string note_entry;               // the entry that note is about
    std::string started_entry;            // what the running game was started through
    bool started_usable = false;          // the check had found that entry usable
    bool check_connection = false;        // "Check connection" pressed: the next check probes whatever its age

    std::shared_ptr<archive::Index> index;
    std::filesystem::path index_folder;

    // Steam connection (steam_option.h): Steam has the game; the checkbox's change runs (Steam closes for it), the value
    // asked for, and the last change's problem code
    bool steam_available = false;
    bool steam_busy = false;
    bool steam_wanted = false;
    std::string steam_error;
    bool started_by_steam = false;  // Steam's Play button started this launcher: Steam is not closed now

    std::string profile;             // the card (the server's JSON) or empty
    std::string account_error;       // why the player is signed out: password limit banned expired server
    bool signing_in = false;
    std::string join_secret;         // kept until the server has sent the invitation
    ULONGLONG join_until = 0;
    bool join_asked = false;         // a Join waits for the player's answer on the page
};

extern App app;

// One line in session\launcher.log, which goes into every log zip for support.
void log_line(const std::string& text);

std::string ui_language();

bool launcher_update_available();

void take_release(const release::Release& found, const std::string& server_json);

std::string state_json();

runtime_files::Config start_config();

// The player's settings that decide the way in (entries.h has the rules).
entries::Choice connection_choice();

// The entry the player fixed (Settings, or a `server =` line that names an entry's sign-in address); empty: automatic.
std::string fixed_entry();

// host:port of the sign-in the game starts with, and the name of its entry (empty: the build's or a custom server).
std::string play_server();
std::string play_entry();

// The page's "connection" object: the entries' names, the setting, the last check's result and the last start's note.
std::string connection_json();

std::filesystem::path logs_folder();
