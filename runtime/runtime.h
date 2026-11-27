// The in-game runtime: started once inside the game process, before the game's own code runs.
#pragma once
#include "core/settings.h"

namespace runtime {

// Called from DllMain: only what is safe under the loader lock happens here, the rest is deferred.
void start(const Settings& settings);

}  // namespace runtime
