// A feature: one change to the game, registered by one line at the end of its own file.
#pragma once
#include <vector>

#include "core/settings.h"

namespace runtime {

struct Start {
    const Settings& settings;
    bool packages;  // package archives are mounted
    bool patched;   // the game takes them (the package patches are in), or none are mounted
    bool flash;     // the bridge to the game's movies is resolved (flash/bridge.h)
};

struct Feature {
    const char* name;
    // Runs under the loader lock: memory changes, import redirects and file reads only. A feature this start does
    // not need returns true.
    bool (*install)(const Start& start);
    // Work that must wait until the loader lock is free (core/deferred.h).
    void (*deferred)() = nullptr;
    bool (*self_test)() = nullptr;
    // The other features' deferred work depends on it: the release's switch-off list cannot name it.
    bool essential = false;
};

// What became of a feature at this start.
enum class Installed {
    yes,
    failed,
    off,  // the signed release switches it off (runtime.cfg feature_off): its install never ran
};

// The release's kill switch: a feature whose name stands in `settings.features_off` is left out, unless essential.
bool switched_off(const Settings& settings, const Feature& feature);

// Installs every feature of `list` that is not switched off and queues its deferred work; one log line for each
// that is off or failed.
std::vector<Installed> install_features(const Start& start, const std::vector<Feature>& list);

// The feature's file must be linked as an object file, never from a static library, or the linker drops it.
struct Registration {
    explicit Registration(const Feature& feature);
};

const std::vector<Feature>& registered_features();

}  // namespace runtime
