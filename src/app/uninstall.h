// --uninstall: everything the launcher made goes, nothing else; Steam's copy is never touched.
#pragma once
#include <filesystem>
#include <string>
#include <vector>

#include "result.h"
#include "self_install.h"

namespace uninstall {

// `game_folder` may be empty; `notes` lists what stayed and why.
Result run(const self_install::Places& places, const std::filesystem::path& own_exe,
           const std::filesystem::path& game_folder, const std::filesystem::path& data_folder, bool keep_game,
           std::vector<std::string>& notes);

}  // namespace uninstall
