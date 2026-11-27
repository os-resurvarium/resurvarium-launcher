// Points the game exe's imports at our functions; the exe has no relocations, so it sits at its fixed base.
#pragma once

namespace runtime::imports {

bool redirect(const char* dll, const char* function, void* replacement, void** original);

// The slot first points at the loader's resolver, so *original comes from the loaded DLL. Loads the DLL: deferred
// work only, never under the loader lock.
bool redirect_delayed(const char* dll, const char* function, void* replacement, void** original);

struct Redirect {
    const char* function;
    void* replacement;
    void** original;
};

// A function the exe does not import still gets its real address in *original, for our own calls.
int redirect_kernel32(Redirect* redirects, int count);

}  // namespace runtime::imports
