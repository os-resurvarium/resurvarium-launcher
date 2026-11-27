// resurvarium_hook.dll: the starter's way in, with settings in environment variables.
// shortcut: development tools only, goes once they move to the proxy
#include <windows.h>

#include "../../runtime.h"

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(instance);
        runtime::start(runtime::settings_from_environment());
    }
    return TRUE;
}
