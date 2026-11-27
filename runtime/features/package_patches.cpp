#include "package_patches.h"

#include <windows.h>

#include "../core/log.h"

namespace runtime::features::package_patches {
namespace {

const std::vector<memory::Patch> PATCHES = {
    // the game's archives carry an RSA signature that packages cannot: the check answers "valid"
    {"archive signature check off", 0x20072e7f0ull,
     {0x4c, 0x89, 0x4c, 0x24, 0x20, 0x44, 0x89, 0x44, 0x24, 0x18, 0x48, 0x89, 0x54, 0x24, 0x10, 0x48, 0x89, 0x4c, 0x24,
      0x08, 0x48, 0x81, 0xec, 0x08, 0x01, 0x00, 0x00},
     {0x31, 0xc0, 0xc3}},
    // big maps overflow the render octree's 8192 nodes at load; render only, no part of the simulation
    {"render scene octree 65536 nodes", 0x2004c51fcull,
     {0xba, 0x00, 0x20, 0x00, 0x00, 0x0f, 0x28, 0xd6, 0xe8},
     {0xba, 0x00, 0x00, 0x01, 0x00}},
};

// Dense places of big maps overflow the surface list's 16384 entries; every use goes through its begin / end /
// capacity pointers, so after the constructor they can point at a larger block.
constexpr uint64_t SURFACE_LIST_CALL = 0x2004c7491ull;
constexpr uint8_t SURFACE_LIST_BYTES[5] = {0xe8, 0x2a, 0x42, 0xfb, 0xff};
constexpr uint64_t SURFACE_LIST_CONSTRUCTOR = 0x20047b6c0ull;
constexpr size_t SURFACE_LIST_ENTRIES = 65536;
constexpr size_t SURFACE_LIST_ENTRY_SIZE = 0x160;
constexpr size_t LIST_BEGIN = 0xa8;
constexpr size_t LIST_END = 0xb0;
constexpr size_t LIST_CAPACITY = 0xb8;

void* construct_with_large_list(void* storage) {
    using Constructor = void* (*)(void*);
    auto* manager = (uint8_t*)((Constructor)SURFACE_LIST_CONSTRUCTOR)(storage);
    size_t size = SURFACE_LIST_ENTRIES * SURFACE_LIST_ENTRY_SIZE;
    auto* block = (uint8_t*)VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!block) {
        log::line("surface list: no memory for %zu entries, the shipped 16384 stay", SURFACE_LIST_ENTRIES);
        return manager;
    }
    *(uint8_t**)(manager + LIST_BEGIN) = block;
    *(uint8_t**)(manager + LIST_END) = block;
    *(uint8_t**)(manager + LIST_CAPACITY) = block + size;
    log::line("surface list: %zu entries", SURFACE_LIST_ENTRIES);
    return manager;
}

}  // namespace

bool apply() {
    return memory::apply(PATCHES);
}

const std::vector<memory::Patch>& list() {
    return PATCHES;
}

void apply_surface_list() {
    bool applied = memory::redirect_call(SURFACE_LIST_CALL, SURFACE_LIST_BYTES, (void*)&construct_with_large_list);
    log::line("patch 'render surface list 65536' at %#llx: %s", SURFACE_LIST_CALL,
              applied ? "on" : "unexpected bytes (other build?), not applied");
}

}  // namespace runtime::features::package_patches
