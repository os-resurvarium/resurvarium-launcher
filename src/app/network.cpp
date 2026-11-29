#include "network.h"

#include <windows.h>

#include <netlistmgr.h>

#include <algorithm>
#include <vector>

#include "../core.h"

namespace network {

namespace {

// The ids of the connected networks as Windows' Network List Manager knows them (what Windows itself remembers a
// network by), sorted so their order does not matter.
std::vector<std::string> connected_ids() {
    std::vector<std::string> ids;
    INetworkListManager* manager = nullptr;
    if (FAILED(CoCreateInstance(CLSID_NetworkListManager, nullptr, CLSCTX_ALL, IID_INetworkListManager,
                                reinterpret_cast<void**>(&manager)))) {
        return ids;
    }
    IEnumNetworks* networks = nullptr;
    if (SUCCEEDED(manager->GetNetworks(NLM_ENUM_NETWORK_CONNECTED, &networks))) {
        INetwork* one = nullptr;
        while (networks->Next(1, &one, nullptr) == S_OK) {
            GUID id{};
            if (SUCCEEDED(one->GetNetworkId(&id))) {
                ids.emplace_back(reinterpret_cast<const char*>(&id), sizeof(id));
            }
            one->Release();
        }
        networks->Release();
    }
    manager->Release();
    std::sort(ids.begin(), ids.end());
    return ids;
}

}  // namespace

std::string current() {
    // the check runs on worker threads, which have no COM apartment of their own
    HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string all;
    for (const std::string& id : connected_ids()) {
        all += id;
    }
    if (SUCCEEDED(initialized)) {
        CoUninitialize();
    }
    return all.empty() ? std::string() : core::sha256_hex(all).substr(0, 16);
}

}  // namespace network
