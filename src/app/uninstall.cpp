#include "uninstall.h"

#include <windows.h>

#include "../core.h"
#include "game.h"
#include "owned.h"
#include "runtime_files.h"

namespace fs = std::filesystem;

namespace uninstall {

namespace {

bool contains(const fs::path& outer, const fs::path& inner) {
    std::error_code error;
    fs::path relative = fs::relative(inner, outer, error);
    return !error && !relative.empty() && relative.native().rfind(L"..", 0) != 0;
}

}  // namespace

Result run(const self_install::Places& places, const fs::path& own_exe, const fs::path& game_folder,
           const fs::path& data_folder, bool keep_game, std::vector<std::string>& notes) {
    owned::Record record;
    bool ours = !game_folder.empty() && owned::read(game_folder, record);
    if (ours) {
        if (!game::running(game_folder).empty()) {
            return Result::failure("game_running", "the game runs from " + core::narrow(game_folder.wstring()));
        }
        Result restored = runtime_files::restore(game_folder);
        if (!restored.ok) {
            return restored;
        }
        if (!keep_game) {
            std::vector<std::string> kept;
            Result removed = owned::remove_files(game_folder, kept);
            if (!removed.ok) {
                return removed;
            }
            if (!kept.empty()) {
                notes.push_back(std::to_string(kept.size()) + " files the launcher did not make stay in " +
                                core::narrow(game_folder.wstring()));
            }
        } else {
            notes.push_back("the game folder stays as a plain game: " + core::narrow(game_folder.wstring()));
        }
    }
    // the data folder is the launcher's alone, unless the player put the game folder inside it
    std::error_code error;
    for (const auto& item : fs::directory_iterator(data_folder, error)) {
        if (ours && keep_game && (contains(item.path(), game_folder) || item.path() == game_folder)) {
            continue;
        }
        fs::remove_all(item.path(), error);
        if (error) {
            notes.push_back("could not remove " + core::narrow(item.path().wstring()) + " (" + error.message() + ")");
            error.clear();
        }
    }
    RemoveDirectoryW(data_folder.c_str());
    std::vector<fs::path> left;
    Result program = self_install::uninstall(places, own_exe, left);
    for (const fs::path& file : left) {
        if (!fs::equivalent(file, own_exe, error)) {
            notes.push_back("could not remove " + core::narrow(file.wstring()));
        }
    }
    return program;
}

}  // namespace uninstall
