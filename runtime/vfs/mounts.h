// Packages appear to the game as game\resources.NN.db: its kernel32 file calls are answered from the package files.
#pragma once
#include <windows.h>

#include <string>
#include <vector>

namespace runtime::mounts {

struct Mount {
    std::wstring name;          // resources.NN.db
    std::wstring virtual_path;  // lower case
    std::wstring real_path;
};

void set_game_folder(const std::wstring& game_folder);

// "resources.NN.db<TAB>real path" per line.
bool read(const std::wstring& list_path);

void add(const std::wstring& name, const std::wstring& real_path);

const std::vector<Mount>& all();

// Returns how many of the game's imports were found.
int install();

// For the self-test, which calls them as the game does.
HANDLE WINAPI find_first(LPCWSTR name, FINDEX_INFO_LEVELS level, LPVOID data, FINDEX_SEARCH_OPS search,
                         LPVOID filter, DWORD flags);
BOOL WINAPI find_next(HANDLE handle, LPWIN32_FIND_DATAW data);
BOOL WINAPI find_close(HANDLE handle);
HANDLE WINAPI create_file_a(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES security, DWORD creation,
                            DWORD flags, HANDLE template_file);

}  // namespace runtime::mounts
