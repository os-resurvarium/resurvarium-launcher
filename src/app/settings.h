// The launcher's settings: %LOCALAPPDATA%\Resurvarium\launcher.cfg.
#pragma once
#include <filesystem>
#include <map>
#include <string>

#include "endpoints.h"
#include "result.h"

namespace settings {

struct Settings {
    std::string game_path;     // empty: look in Steam's libraries
    std::string install_path;  // empty: beside the source
    long long installed_release = 0;
    // A move of the game folder that has not ended (jobs.cpp): the folder being built, and the old one still to
    // remove. A launcher start that finds one finishes the cleanup, so one complete game folder remains.
    std::string move_to;
    std::string move_from;
    std::string voice = "auto";  // auto: the language the original launcher stored
    bool hide = true;
    // Steam connection (steam_option.h), off until the player ticks it: Steam's Play button opens the launcher, the game
    // shows as played on Steam and unlocks its Steam achievements (runtime steam.cpp)
    bool steam = false;
    bool visual_patch = false;
    std::string ui_lang;  // empty: from Windows' language
    // saved only when they differ from the build's defaults, so a later build can move them
    std::string server = DEFAULT_SERVER;
    std::string site = DEFAULT_SITE;
    std::string entry = "auto";  // the way into the server: auto (the connection check picks), or an entry's name
    bool reach_probe = false;    // the server's last answer said its game ports answer the connection check
    std::string lobby_trouble;   // reach::to_text: entries whose lobby did not open although the check had passed
    long long checked = 0;  // unix seconds
    long long release_sequence = 0;  // a lower one is refused (rollback)
    // encrypted for this Windows user (DPAPI); the password is never kept
    std::string email;
    std::string token;
};

// The values that reach the game's command line and the launcher's files: anything else is refused.
bool valid_voice(const std::string& voice);    // auto, or a language of core::language_of
bool valid_server(const std::string& server);  // host:port
bool valid_site(const std::string& site);      // a host name

std::filesystem::path data_folder();
Settings load();
Result save(const Settings& values);

}  // namespace settings
