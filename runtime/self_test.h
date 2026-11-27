// The self-test: package patches, features and packages checked before the game's code runs.
#pragma once
#include <vector>

#include "core/settings.h"

namespace runtime {

bool self_test(const Settings& settings, const std::vector<bool>& installed);

}  // namespace runtime
