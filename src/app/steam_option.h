// Steam connection (one checkbox, off by default, nothing automatic). On: Steam's Play button for Survarium (app 355840)
// starts the launcher, the launch option `"<launcher>" %command%` in every Steam account's
// userdata\<id>\config\localconfig.vdf (the launcher ignores the path Steam adds). Off: ours is removed. Steam keeps that
// file in memory and writes it back when it ends, so it is changed only while Steam is closed: a running Steam is shut
// down for it and started again. A player's own option that ours replaces is remembered and put back when ours goes.
#pragma once
#include <filesystem>
#include <map>
#include <string>

#include "result.h"

namespace steam_option {

// Remembered own options, by Steam account (its userdata folder name).
using Remembered = std::map<std::string, std::string>;

// The app's LaunchOptions in a localconfig.vdf text ("" when none).
std::string option_of(const std::string& vdf);
// The text with the app's LaunchOptions set to `value` (`value` "" removes it); unchanged when the text has no apps
// block, or when the player has an option of their own and `replace_own` is false.
std::string with_option(const std::string& vdf, const std::string& value, bool replace_own = false);
// The text without a LaunchOptions of ours; any other stays.
std::string without_option(const std::string& vdf);
// Exactly ours: `"<folder>\ResurvariumLauncher.exe" %command%` (older test builds: resurvarium.exe), nothing else.
bool is_ours(const std::string& option);
// One account's file with the connection on (`value` ours; an own option goes to `own`) or off (ours goes; `own`, when
// set, comes back and is cleared). An own option with a line break or a tab cannot be remembered and is left alone.
std::string connected(const std::string& vdf, bool on, const std::string& value, std::string& own);

// Steam is installed and one of its libraries holds Survarium; never under Wine (Linux), whose Steam is a stand-in and
// whose real Steam keeps its files where a Windows program cannot reach them.
bool available();
// Steam runs (its registry pid is steam.exe, or Windows refuses to look: Steam as administrator).
bool steam_running();
// Steam runs one of its games now: Steam is not closed under it.
bool game_running();
// This launcher was started by Steam's Play button: Steam counts it as the running game, so Steam is not closed now.
bool started_by_steam();
// Some Steam account on this PC has our launch option.
bool ours_set();

// The remembered own options (the launcher's data folder; one line per account: its id, a tab, the option).
Remembered load_remembered(const std::filesystem::path& file);
void save_remembered(const std::filesystem::path& file, const Remembered& remembered);

// Turns the connection on (`launcher` set in every account) or off (ours removed); Steam is closed first and started
// again. `remembered` holds the own options ours replaced (filled when on, given back and emptied when off).
Result connect(bool on, const std::filesystem::path& launcher, Remembered& remembered);

}  // namespace steam_option
