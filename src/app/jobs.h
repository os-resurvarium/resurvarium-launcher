// The long jobs, one at a time on a worker: set up, update, repair, move, and the launcher's own update.
#pragma once
#include <filesystem>
#include <string>

namespace jobs {

struct Done;  // delivered to the window as WM_APP_JOB

// setup, update or repair; not while the game, another job or a check runs.
void start(const std::string& name);

void move_to(const std::filesystem::path& folder);

// Never in the middle of the swap or the self-test.
void cancel();

void apply(Done* done);  // on the window's thread; deletes `done`

void update_launcher();
void apply_launcher_update(std::string* error);  // deletes `error`

}  // namespace jobs
