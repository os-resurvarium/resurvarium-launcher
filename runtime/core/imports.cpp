#include "imports.h"

#include <windows.h>

#include <cstdint>
#include <cstring>

#include "../../src/common.h"

namespace runtime::imports {
namespace {

IMAGE_DATA_DIRECTORY directory(int index) {
    auto* image = (uint8_t*)IMAGE_BASE;
    auto* headers = (IMAGE_NT_HEADERS64*)(image + ((IMAGE_DOS_HEADER*)image)->e_lfanew);
    return headers->OptionalHeader.DataDirectory[index];
}

const char* name_of(const IMAGE_THUNK_DATA64* entry) {
    if (IMAGE_SNAP_BY_ORDINAL64(entry->u1.Ordinal)) {
        return nullptr;
    }
    return (const char*)((IMAGE_IMPORT_BY_NAME*)(IMAGE_BASE + entry->u1.AddressOfData))->Name;
}

void write_slot(IMAGE_THUNK_DATA64* slot, void* value) {
    DWORD old_protection = 0;
    VirtualProtect(&slot->u1.Function, sizeof(uint64_t), PAGE_READWRITE, &old_protection);
    slot->u1.Function = (uint64_t)value;
    DWORD ignored = 0;
    VirtualProtect(&slot->u1.Function, sizeof(uint64_t), old_protection, &ignored);
}

}  // namespace

bool redirect(const char* dll, const char* function, void* replacement, void** original) {
    auto* image = (uint8_t*)IMAGE_BASE;
    IMAGE_DATA_DIRECTORY table = directory(IMAGE_DIRECTORY_ENTRY_IMPORT);
    for (auto* descriptor = (IMAGE_IMPORT_DESCRIPTOR*)(image + table.VirtualAddress); descriptor->Name; descriptor++) {
        if (_stricmp((char*)(image + descriptor->Name), dll) != 0) {
            continue;
        }
        auto* names = (IMAGE_THUNK_DATA64*)(image + descriptor->OriginalFirstThunk);
        auto* slots = (IMAGE_THUNK_DATA64*)(image + descriptor->FirstThunk);
        for (; names->u1.AddressOfData; names++, slots++) {
            const char* name = name_of(names);
            if (!name || strcmp(name, function) != 0) {
                continue;
            }
            *original = (void*)slots->u1.Function;
            write_slot(slots, replacement);
            return true;
        }
    }
    return false;
}

bool redirect_delayed(const char* dll, const char* function, void* replacement, void** original) {
    auto* image = (uint8_t*)IMAGE_BASE;
    IMAGE_DATA_DIRECTORY table = directory(IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT);
    if (!table.VirtualAddress) {
        return false;
    }
    for (auto* descriptor = (IMAGE_DELAYLOAD_DESCRIPTOR*)(image + table.VirtualAddress); descriptor->DllNameRVA;
         descriptor++) {
        if (_stricmp((char*)(image + descriptor->DllNameRVA), dll) != 0) {
            continue;
        }
        auto* names = (IMAGE_THUNK_DATA64*)(image + descriptor->ImportNameTableRVA);
        auto* slots = (IMAGE_THUNK_DATA64*)(image + descriptor->ImportAddressTableRVA);
        for (; names->u1.AddressOfData; names++, slots++) {
            const char* name = name_of(names);
            if (!name || strcmp(name, function) != 0) {
                continue;
            }
            HMODULE module = LoadLibraryA(dll);
            *original = module ? (void*)GetProcAddress(module, function) : nullptr;
            if (!*original) {
                return false;
            }
            write_slot(slots, replacement);
            return true;
        }
    }
    return false;
}

int redirect_kernel32(Redirect* redirects, int count) {
    auto* image = (uint8_t*)IMAGE_BASE;
    IMAGE_DATA_DIRECTORY table = directory(IMAGE_DIRECTORY_ENTRY_IMPORT);
    int found = 0;
    for (auto* descriptor = (IMAGE_IMPORT_DESCRIPTOR*)(image + table.VirtualAddress); descriptor->Name; descriptor++) {
        if (_stricmp((char*)(image + descriptor->Name), "kernel32.dll") != 0) {
            continue;
        }
        auto* names = (IMAGE_THUNK_DATA64*)(image + descriptor->OriginalFirstThunk);
        auto* slots = (IMAGE_THUNK_DATA64*)(image + descriptor->FirstThunk);
        for (; names->u1.AddressOfData; names++, slots++) {
            const char* name = name_of(names);
            for (int index = 0; name && index < count; index++) {
                if (strcmp(name, redirects[index].function) != 0) {
                    continue;
                }
                *redirects[index].original = (void*)slots->u1.Function;
                write_slot(slots, redirects[index].replacement);
                found++;
            }
        }
    }
    HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
    for (int index = 0; index < count; index++) {
        if (kernel32 && !*redirects[index].original) {
            *redirects[index].original = (void*)GetProcAddress(kernel32, redirects[index].function);
        }
    }
    return found;
}

}  // namespace runtime::imports
