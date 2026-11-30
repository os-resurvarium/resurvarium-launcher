#include "phase.h"

namespace phase {

std::string of(const Facts& facts) {
    if (facts.game_running) {
        return "running";
    }
    if (facts.folder_known && facts.busy) {
        return "busy";
    }
    if (!facts.folder_known || (!facts.source_has_game && !facts.claimed)) {
        return "no_game";
    }
    if (!facts.build_ok) {
        return "wrong_build";
    }
    if (facts.stuck) {
        return "stuck";
    }
    if (!facts.claimed) {
        return "setup";
    }
    if (!facts.work_pending) {
        return "ready";
    }
    if (facts.may_repair) {
        return "update";
    }
    return facts.startable ? "ready" : "update";
}

bool may_start_by_itself(bool asked, bool failure_shown, bool source_moved, bool launcher_update) {
    return asked || (!failure_shown && !source_moved && !launcher_update);
}

bool Repairs::allow(const std::string& pending_state) {
    return tried.insert(pending_state).second;
}

}  // namespace phase
