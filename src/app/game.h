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
// Zips the game's logs and fresh crash reports for support; the newest 5 zips are kept.
std::filesystem::path save_logs(const std::filesystem::path& game_log, const std::filesystem::path& logs_folder);

}  // namespace game
