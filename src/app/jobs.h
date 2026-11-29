// The long jobs, one at a time on a worker: set up, update, repair, move, and the launcher's own update.
#pragma once
#include <filesystem>
#include <string>

#include "relocation.h"

namespace jobs {

struct Done;  // delivered to the window as WM_APP_JOB

// setup, update or repair; not while the game, another job or a check runs.
void start(const std::string& name);

// What moving the game folder into (or to) `chosen` would do: the target, whether the files are linked or copied, the
// bytes and the free space, or why it is refused. Nothing is changed; the target is remembered for confirm_move.
relocation::Plan plan_move(const std::filesystem::path& chosen);

// The same for a target named outright (Rebuild: the default folder beside the folder the game folder is built from).
relocation::Plan plan_move_to(const std::filesystem::path& target);

// The move the player confirmed in the page: to the planned target, after the plan is made again and still allows it.
// The new folder is built first; only when it stands does the setting point at it, and then the old one is removed.
void confirm_move();

// At the launcher's start: a move that a crash or a power cut ended is cleaned up (a half-built target is discarded,
// an old folder whose removal was cut short is removed), so the setting points at the one complete game folder.
void recover_move();

// Never in the middle of the swap or the self-test.
void cancel();

void apply(Done* done);  // on the window's thread; deletes `done`

void update_launcher();
void apply_launcher_update(std::string* error);  // deletes `error`

}  // namespace jobs
