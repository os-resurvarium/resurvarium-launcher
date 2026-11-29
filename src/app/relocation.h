// Moving the launcher's game folder to another place: what the move will do, said before it starts, what it refuses,
// and how a move that did not end is cleaned up so that one complete game folder remains.
#pragma once
#include <filesystem>
#include <string>

#include "result.h"

namespace relocation {

// What the player is told before a move; `refusal` empty: the move may run.
struct Plan {
    std::filesystem::path target;
    // same: the current game folder; inside_folder: inside it; inside_source: the folder the game folder is built
    // from, inside it or holding it; not_empty: files are there already; space: too little room for the copy
    std::string refusal;
    bool linked = false;         // the files become hard links (the target is on the source folder's drive)
    long long copy_bytes = 0;    // what is written at the target: copies and downloads
    long long needed_bytes = 0;  // copy_bytes and the reserve
    long long free_bytes = -1;   // free at the target; -1: Windows does not say
};

// The folder the game folder goes to: the chosen folder when it is empty, else (and always at a drive's root) a
// "Survarium" folder inside it.
std::filesystem::path target_of(const std::filesystem::path& chosen, bool chosen_is_empty);

// `path` is `folder` or lies inside it (letter case and . / .. do not matter; neither needs to exist).
bool within(const std::filesystem::path& path, const std::filesystem::path& folder);

// Why the game folder cannot go to `target`, by the places alone (same, inside_folder, inside_source, not_empty), or
// empty. `current` is the game folder now, `source` the folder it is built from (never written).
std::string refusal(const std::filesystem::path& target, const std::filesystem::path& current,
                    const std::filesystem::path& source);

// The room a copy of `copy_bytes` must find: the bytes and a reserve of a twentieth, at most 1 GB. Links copy next
// to nothing, so a move on the source's drive passes with almost no free space.
long long needed(long long copy_bytes);

// False only when the free space is known and smaller than needed(copy_bytes).
bool fits(long long copy_bytes, long long free_bytes);

// A target a move began to build and did not finish: everything the launcher made there goes (its files, unfinished
// parts, its record); files of others stay. A folder that is not the launcher's is not touched.
Result discard(const std::filesystem::path& target);

}  // namespace relocation
