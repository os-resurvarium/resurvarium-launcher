// A stand-in for a DXGI wrapper (a DXVK dxgi.dll, a ReShade build): it only exports what the diagnostics look for.
#include <windows.h>

extern "C" __declspec(dllexport) HRESULT WINAPI CreateDXGIFactory(const IID*, void** factory) {
    if (factory) {
        *factory = nullptr;
    }
    return E_NOTIMPL;
}
