// Checked changes to the game's code: written only where the expected bytes are, so another build stays untouched.
#pragma once
#include <cstdint>
#include <cstring>
#include <vector>

namespace runtime::memory {

struct Patch {
    const char* name;
    uint64_t address;
    std::vector<uint8_t> expected;
    std::vector<uint8_t> replacement;
};

bool write_code(uint64_t address, const uint8_t* bytes, size_t size);

// All or nothing: every patch is checked before the first one is written.
bool apply(const std::vector<Patch>& patches);

bool holds(uint64_t address, const uint8_t* bytes, size_t size);

// __except filter for reads of the game's objects: they can be freed under us, so a fault means "not now".
inline int any_fault(unsigned long /* exception code */) {
    return 1;  // EXCEPTION_EXECUTE_HANDLER
}

void* code_near(uint64_t target, size_t size);

// A call (0xe8; a longer `call [import]` gets NOPs after it) or tail jump (0xe9), through a stub within rel32 reach.
bool redirect(uint64_t call_site, const uint8_t* expected, size_t size, void* function, uint8_t opcode);

template <size_t N>
bool redirect_call(uint64_t call_site, const uint8_t (&expected)[N], void* function, uint8_t opcode = 0xe8) {
    static_assert(N >= 5, "a rel32 call needs 5 bytes");
    return redirect(call_site, expected, N, function, opcode);
}

}  // namespace runtime::memory
