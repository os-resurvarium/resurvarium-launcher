// Finds, checks, starts and watches the game, and keeps its logs.
#pragma once
#include <windows.h>
#include <filesystem>
#include <string>
#include <vector>

namespace game {

bool has_game(const std::filesystem::path& folder);
std::filesystem::path exe_of(const std::filesystem::path& folder);
// The folder found is only a source: the launcher never writes into it.
std::filesystem::path find(const std::string& configured);
bool build_ok(const std::filesystem::path& folder, const std::string& expected_sha256);
// By full image path, never by name alone.
std::vector<DWORD> running(const std::filesystem::path& folder);
void close(const std::vector<DWORD>& process_ids);
// Null with `error` when it cannot start.
HANDLE start(const std::filesystem::path& folder, const std::string& server, const std::string& voice,
             const std::filesystem::path& game_log, std::string& error);
// The start itself: `exe` with the game's options, its log (stdout) written to `game_log` and its stderr to
// warnings_of(game_log) as they are produced, so a game that is killed leaves every line it logged. The handle ends
// when the game has.
std::filesystem::path warnings_of(const std::filesystem::path& game_log);
HANDLE start_logged(const std::filesystem::path& exe, const std::string& server, const std::string& language,
                    const std::filesystem::path& game_log, std::string& error);
// Steam's library folders: Steam itself and every "path" in steamapps\\libraryfolders.vdf (none without Steam).
std::vector<std::filesystem::path> steam_libraries();
// user.cfg's text with `email` as the remembered login (account_name) and without the old account's remember token
// (account_digest), so the game shows that account and asks its password once. Unchanged when the login is already
// `email` (letter case ignored) or `email` is no plain address; every other line stays as it is.
std::string with_login(const std::string& user_cfg_text, const std::string& email);
// Rewrites %LOCALAPPDATA%\Survarium-Steam\user.cfg with with_login; a missing file stays missing. A note for the log.
std::string remember_login(const std::string& email);
// user.cfg's text for a support zip: without the lines that name the player or let someone sign in as him (the
// remembered login account_*, the Steam account sn_account_* and the Steam ticket app_ticket*).
std::string for_support(const std::string& user_cfg_text);
// Zips the game's logs and fresh crash reports for support (user.cfg through for_support); the newest 5 are kept.
std::filesystem::path save_logs(const std::filesystem::path& game_log, const std::filesystem::path& logs_folder);

}  // namespace game
