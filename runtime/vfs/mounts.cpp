#include "mounts.h"

#include <cstdio>
#include <map>
#include <mutex>

#include "../core/imports.h"
#include "../core/log.h"
#include "../core/text.h"

namespace runtime::mounts {
namespace {

struct Listing {
    std::vector<size_t> pending;  // mounts still to list after the real files
    size_t next = 0;
};

std::wstring game_folder;
std::vector<Mount> mounts;
std::map<HANDLE, Listing> listings;
std::mutex listings_lock;

decltype(&FindFirstFileExW) real_find_first = nullptr;
decltype(&FindNextFileW) real_find_next = nullptr;
decltype(&FindClose) real_find_close = nullptr;
decltype(&CreateFileW) real_create_file_w = nullptr;
decltype(&CreateFileA) real_create_file_a = nullptr;
decltype(&GetFileAttributesW) real_attributes_w = nullptr;
decltype(&GetFileAttributesA) real_attributes_a = nullptr;
decltype(&GetFileAttributesExW) real_attributes_ex_w = nullptr;

const Mount* mount_for(const wchar_t* path) {
    if (!path || mounts.empty()) {
        return nullptr;
    }
    std::wstring wanted = text::full_path(path);
    for (const Mount& mount : mounts) {
        if (mount.virtual_path == wanted) {
            return &mount;
        }
    }
    return nullptr;
}

const Mount* mount_for(const char* path) {
    return path ? mount_for(text::widen(path, CP_ACP).c_str()) : nullptr;
}

bool wildcard_match(const wchar_t* pattern, const wchar_t* name) {
    if (*pattern == L'\0') {
        return *name == L'\0';
    }
    if (*pattern == L'*') {
        return wildcard_match(pattern + 1, name) || (*name && wildcard_match(pattern, name + 1));
    }
    if (*name && (*pattern == L'?' || towlower(*pattern) == towlower(*name))) {
        return wildcard_match(pattern + 1, name + 1);
    }
    return false;
}

void fill_find_data(const Mount& mount, WIN32_FIND_DATAW* data) {
    WIN32_FILE_ATTRIBUTE_DATA attributes{};
    real_attributes_ex_w(mount.real_path.c_str(), GetFileExInfoStandard, &attributes);
    memset(data, 0, sizeof(*data));
    data->dwFileAttributes = attributes.dwFileAttributes;
    data->ftCreationTime = attributes.ftCreationTime;
    data->ftLastAccessTime = attributes.ftLastAccessTime;
    data->ftLastWriteTime = attributes.ftLastWriteTime;
    data->nFileSizeHigh = attributes.nFileSizeHigh;
    data->nFileSizeLow = attributes.nFileSizeLow;
    wcsncpy_s(data->cFileName, mount.name.c_str(), _TRUNCATE);
}

HANDLE WINAPI create_file_w(LPCWSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security, DWORD creation,
                            DWORD flags, HANDLE template_file) {
    const Mount* mount = mount_for(name);
    if (mount) {
        log::line("open %s -> %s", text::narrow(mount->name).c_str(), text::narrow(mount->real_path).c_str());
        return real_create_file_w(mount->real_path.c_str(), access, share, security, creation, flags, template_file);
    }
    return real_create_file_w(name, access, share, security, creation, flags, template_file);
}

DWORD WINAPI attributes_w(LPCWSTR name) {
    const Mount* mount = mount_for(name);
    return real_attributes_w(mount ? mount->real_path.c_str() : name);
}

DWORD WINAPI attributes_a(LPCSTR name) {
    const Mount* mount = mount_for(name);
    return mount ? real_attributes_w(mount->real_path.c_str()) : real_attributes_a(name);
}

BOOL WINAPI attributes_ex_w(LPCWSTR name, GET_FILEEX_INFO_LEVELS level, LPVOID data) {
    const Mount* mount = mount_for(name);
    return real_attributes_ex_w(mount ? mount->real_path.c_str() : name, level, data);
}

}  // namespace

void set_game_folder(const std::wstring& folder) {
    game_folder = folder;
}

void add(const std::wstring& name, const std::wstring& real_path) {
    Mount mount;
    mount.name = name;
    mount.real_path = real_path;
    mount.virtual_path = game_folder + L"\\" + text::lower(name);
    log::line("mod archive %s = %s", text::narrow(name).c_str(), text::narrow(real_path).c_str());
    mounts.push_back(mount);
}

bool read(const std::wstring& list_path) {
    FILE* file = _wfopen(list_path.c_str(), L"rb");
    if (!file) {
        log::line("no mount list %s", text::narrow(list_path).c_str());
        return false;
    }
    char row[4096];
    while (fgets(row, sizeof(row), file)) {
        std::string line_text(row);
        while (!line_text.empty() && (line_text.back() == '\n' || line_text.back() == '\r')) {
            line_text.pop_back();
        }
        size_t tab = line_text.find('\t');
        if (tab == std::string::npos) {
            continue;
        }
        add(text::widen(line_text.substr(0, tab).c_str(), CP_UTF8),
            text::widen(line_text.substr(tab + 1).c_str(), CP_UTF8));
    }
    fclose(file);
    return true;
}

const std::vector<Mount>& all() {
    return mounts;
}

HANDLE WINAPI find_first(LPCWSTR name, FINDEX_INFO_LEVELS level, LPVOID data, FINDEX_SEARCH_OPS search,
                         LPVOID filter, DWORD flags) {
    HANDLE handle = real_find_first(name, level, data, search, filter, flags);
    if (handle == INVALID_HANDLE_VALUE || !name || mounts.empty()) {
        return handle;
    }
    std::wstring pattern_path = text::full_path(name);
    size_t cut = pattern_path.find_last_of(L'\\');
    if (cut == std::wstring::npos || pattern_path.substr(0, cut) != game_folder) {
        return handle;
    }
    Listing listing;
    for (size_t index = 0; index < mounts.size(); index++) {
        if (wildcard_match(pattern_path.c_str() + cut + 1, mounts[index].name.c_str())) {
            listing.pending.push_back(index);
        }
    }
    if (!listing.pending.empty()) {
        std::lock_guard<std::mutex> guard(listings_lock);
        listings[handle] = listing;
        log::line("listing %s: %zu mod archive(s) added", text::narrow(pattern_path).c_str(), listing.pending.size());
    }
    return handle;
}

BOOL WINAPI find_next(HANDLE handle, LPWIN32_FIND_DATAW data) {
    if (real_find_next(handle, data)) {
        return TRUE;
    }
    DWORD error = GetLastError();
    std::lock_guard<std::mutex> guard(listings_lock);
    auto found = listings.find(handle);
    if (error != ERROR_NO_MORE_FILES || found == listings.end() || found->second.next >= found->second.pending.size()) {
        SetLastError(error);
        return FALSE;
    }
    fill_find_data(mounts[found->second.pending[found->second.next]], data);
    found->second.next++;
    return TRUE;
}

BOOL WINAPI find_close(HANDLE handle) {
    {
        std::lock_guard<std::mutex> guard(listings_lock);
        listings.erase(handle);
    }
    return real_find_close(handle);
}

HANDLE WINAPI create_file_a(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security, DWORD creation,
                            DWORD flags, HANDLE template_file) {
    const Mount* mount = mount_for(name);
    if (mount) {
        log::line("open (A) %s -> %s", text::narrow(mount->name).c_str(), text::narrow(mount->real_path).c_str());
        return real_create_file_w(mount->real_path.c_str(), access, share, security, creation, flags, template_file);
    }
    return real_create_file_a(name, access, share, security, creation, flags, template_file);
}

int install() {
    imports::Redirect redirects[] = {
        {"FindFirstFileExW", (void*)find_first, (void**)&real_find_first},
        {"FindNextFileW", (void*)find_next, (void**)&real_find_next},
        {"FindClose", (void*)find_close, (void**)&real_find_close},
        {"CreateFileW", (void*)create_file_w, (void**)&real_create_file_w},
        {"CreateFileA", (void*)create_file_a, (void**)&real_create_file_a},
        {"GetFileAttributesW", (void*)attributes_w, (void**)&real_attributes_w},
        {"GetFileAttributesA", (void*)attributes_a, (void**)&real_attributes_a},
        {"GetFileAttributesExW", (void*)attributes_ex_w, (void**)&real_attributes_ex_w},
    };
    return imports::redirect_kernel32(redirects, int(sizeof(redirects) / sizeof(redirects[0])));
}

}  // namespace runtime::mounts
