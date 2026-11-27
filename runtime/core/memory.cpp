#include "memory.h"

#include <windows.h>

#include "log.h"

namespace runtime::memory {

bool write_code(uint64_t address, const uint8_t* bytes, size_t size) {
    DWORD old_protection = 0;
    if (!VirtualProtect((void*)address, size, PAGE_EXECUTE_READWRITE, &old_protection)) {
        return false;
    }
    memcpy((void*)address, bytes, size);
    DWORD ignored = 0;
    VirtualProtect((void*)address, size, old_protection, &ignored);
    FlushInstructionCache(GetCurrentProcess(), (void*)address, size);
    return true;
}

bool holds(uint64_t address, const uint8_t* bytes, size_t size) {
    return memcmp((void*)address, bytes, size) == 0;
}

bool apply(const std::vector<Patch>& patches) {
    for (const Patch& patch : patches) {
        if (!holds(patch.address, patch.expected.data(), patch.expected.size())) {
            log::line("patch '%s': unexpected bytes at %#llx (other build?), no patch applied", patch.name,
                      patch.address);
            return false;
        }
    }
    for (const Patch& patch : patches) {
        if (!write_code(patch.address, patch.replacement.data(), patch.replacement.size())) {
            log::line("patch '%s': cannot write at %#llx (error %lu)", patch.name, patch.address, GetLastError());
            return false;
        }
        log::line("patch '%s' at %#llx", patch.name, patch.address);
    }
    return true;
}

void* code_near(uint64_t target, size_t size) {
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    uint64_t granularity = info.dwAllocationGranularity;
    for (uint64_t step = 1; step < 0x7000; step++) {
        uint64_t candidate = (target - step * granularity) & ~(granularity - 1);
        void* memory = VirtualAlloc((void*)candidate, size, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        if (memory) {
            return memory;
        }
    }
    return nullptr;
}

bool redirect(uint64_t call_site, const uint8_t* expected, size_t size, void* function, uint8_t opcode) {
    if (size < 5 || size > 16 || !holds(call_site, expected, size)) {
        return false;
    }
    auto* stub = (uint8_t*)code_near(call_site, 64);
    if (!stub) {
        return false;
    }
    // the stub: mov rax, <function>; jmp rax
    uint64_t target = (uint64_t)function;
    stub[0] = 0x48;
    stub[1] = 0xb8;
    memcpy(stub + 2, &target, 8);
    stub[10] = 0xff;
    stub[11] = 0xe0;
    int32_t relative = int32_t((uint64_t)stub - (call_site + 5));
    uint8_t call[16];
    memset(call, 0x90, size);
    call[0] = opcode;
    memcpy(call + 1, &relative, 4);
    return write_code(call_site, call, size);
}

}  // namespace runtime::memory
