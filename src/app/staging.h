// Staged updates: every new file is made complete beside its target, then all are renamed into place in one swap,
// so the folder holds the old release or the new one, never a mix.
#pragma once
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "file_list.h"
#include "result.h"

namespace staging {

constexpr wchar_t PART[] = L".resurvarium-part";
constexpr wchar_t OLD[] = L".resurvarium-old";
constexpr wchar_t JOURNAL[] = L"resurvarium_swap.txt";

std::filesystem::path part_of(const std::filesystem::path& target);

// Returns the HTTP status (206 resumed, 200 whole), or 0 without a connection; `on_data` returns false to stop.
using Fetch = std::function<int(const std::string& url, const std::filesystem::path& file, long long offset,
                                const std::function<bool(long long)>& on_data)>;

Fetch network();

// A stop keeps the part file for later.
Result download(const std::filesystem::path& folder, const std::string& base, const file_list::Entry& entry,
                const Fetch& fetch, const std::function<bool(long long)>& on_bytes);

long long remaining(const std::filesystem::path& folder, const std::vector<file_list::Entry>& entries);

struct Change {
    std::string path;
    bool remove = false;  // false: its part file takes its place
};

// Every change or none; parts are kept for a retry.
Result swap(const std::filesystem::path& folder, const std::vector<Change>& changes,
            const std::function<void(long long, long long)>& progress);

// A swap cut short by a crash is undone; false when a file is held: try again later.
bool recover(const std::filesystem::path& folder, std::string& note);

}  // namespace staging
