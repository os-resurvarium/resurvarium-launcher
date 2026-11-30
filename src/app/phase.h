// What the page offers after a check: the rule that only a game folder the game cannot start from blocks Play.
#pragma once
#include <set>
#include <string>

namespace phase {

struct Facts {
    bool game_running = false;     // a game the launcher started runs
    bool folder_known = false;     // there is a place for the launcher's game folder
    bool source_has_game = false;  // the folder it is built from holds the game
    bool busy = false;             // another launcher (another Windows user or session) holds the folder's lock
    bool claimed = false;          // the launcher's game folder exists
    bool build_ok = false;         // the build that will run is 0.69d
    bool stuck = false;            // an earlier game from the launcher's folder still runs
    bool work_pending = false;     // files to put in place or take out
    bool may_repair = false;       // that work may start by itself now (Repairs, no failure shown, no moved source)
    bool startable = false;        // the launcher's folder holds the 0.69d exe, the proxy and the original DLL
};

// checking is the page's own; no_game busy wrong_build stuck setup update ready running (ui/app/page/phases.js).
// Work that cannot start by itself leaves Play open on a folder the game starts from: the swap is all or nothing, so
// a failed update or repair kept the previous release whole; missing or different game files are named, not blocking.
std::string of(const Facts& facts);

// Whether pending work may start by itself (before Repairs is asked): never while a failure is shown, the folder it
// is built from moved (the player chooses), or a newer launcher is offered (its update comes first: its proxy and its
// rules are what the folder is brought to); a click always may.
bool may_start_by_itself(bool asked, bool failure_shown, bool source_moved, bool launcher_update);

// The same pending work starts by itself once per launcher start: a repair that failed, or whose result something
// undoes (an antivirus taking the proxy), never runs again at every check. The player's click always starts one.
class Repairs {
public:
    bool allow(const std::string& pending_state);

private:
    std::set<std::string> tried;
};

}  // namespace phase
