#include "deferred.h"

#include <vector>

namespace runtime::deferred {
namespace {

// No lock: the loader's thread adds and the game's main thread runs, never at the same time.
std::vector<void (*)()> pending;
bool started = false;

}  // namespace

void add(void (*work)()) {
    if (started) {
        work();
        return;
    }
    pending.push_back(work);
}

void run() {
    if (started) {
        return;
    }
    started = true;
    for (auto work : pending) {
        work();
    }
    pending.clear();
}

}  // namespace runtime::deferred
