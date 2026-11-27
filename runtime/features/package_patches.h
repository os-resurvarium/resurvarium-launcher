// What a start with packages needs: archives without Vostok's signature, and room for big maps.
#pragma once
#include <vector>

#include "../core/memory.h"

namespace runtime::features::package_patches {

bool apply();
const std::vector<memory::Patch>& list();

void apply_surface_list();

}  // namespace runtime::features::package_patches
