// A file linked from Steam's folder shares its data with Steam's file: it is never opened for writing, only renamed
// or its name removed.
#pragma once
#include <windows.h>

#include <filesystem>
#include <functional>
#include <string>

#include "result.h"

namespace disk {

std::string windows_error(DWORD code);

bool can_link(const std::filesystem::path& source_folder, const std::filesystem::path& target_folder);

// A copy is made under another name and renamed into place; `on_bytes` returns false to cancel.
Result place(const std::filesystem::path& source, const std::filesystem::path& target, bool allow_link,
             const std::function<bool(long long)>& on_bytes, bool& linked);

// Removes one name only: Steam's name for a linked file keeps its data and attributes.
bool remove(const std::filesystem::path& file);

// Never replaces `to`.
bool rename(const std::filesystem::path& from, const std::filesystem::path& to);

// Via a temporary name, so a reader sees the old or the new file.
Result write_whole(const std::filesystem::path& file, const std::string& bytes);

// -1 when unknown.
long long free_bytes(const std::filesystem::path& folder);

bool same_file(const std::filesystem::path& left, const std::filesystem::path& right);

// 0 when it cannot be read.
unsigned link_count(const std::filesystem::path& file);

}  // namespace disk
