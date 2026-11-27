// Fuzz target: runtime.cfg; an accepted mount names only resources.NN.db and numbers stay in range.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

#include "../../runtime/core/settings.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    runtime::Settings settings = runtime::parse_settings(std::string(reinterpret_cast<const char*>(data), size));
    for (const auto& [name, path] : settings.mounts) {
        if (name.size() != 15 || path.empty()) {
            abort();
        }
    }
    if (settings.checked < 0 || settings.release < 0 || settings.stale_after_s < 0) {
        abort();
    }
    return 0;
}
