#include "relocation.h"

#include <windows.h>

#include <algorithm>
#include <vector>

#include "../core.h"
#include "disk.h"
#include "owned.h"
#include "staging.h"

namespace fs = std::filesystem;

namespace relocation {

namespace {

constexpr long long RESERVE_MAX = 1LL << 30;  // 1 GB
constexpr long long RESERVE_SHARE = 20;       // a twentieth of the copy

// The path as Windows would compare it: absolute, without . and .., lower case, no trailing separator.
std::wstring comparable(const fs::path& path) {
    std::error_code error;
    fs::path whole = fs::weakly_canonical(path, error);
    std::wstring text = (error ? path.lexically_normal() : whole).wstring();
    while (text.size() > 3 && (text.back() == L'\\' || text.back() == L'/')) {
        text.pop_back();
    }
    std::transform(text.begin(), text.end(), text.begin(), [](wchar_t letter) {
        return static_cast<wchar_t>(towlower(letter));
    });
    return text;
}

bool ends_with(const std::wstring& text, const std::wstring& suffix) {
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

}  // namespace

fs::path target_of(const fs::path& chosen, bool chosen_is_empty) {
    std::error_code error;
    bool drive_root = fs::absolute(chosen, error).relative_path().empty();  // never a whole drive: every walk would cover it
    return chosen_is_empty && !drive_root ? chosen : chosen / L"Survarium";
}

bool within(const fs::path& path, const fs::path& folder) {
    if (path.empty() || folder.empty()) {
        return false;
    }
    std::wstring inner = comparable(path);
    std::wstring outer = comparable(folder);
    if (inner == outer) {
        return true;
    }
    if (outer.back() != L'\\') {
        outer += L'\\';
    }
    return inner.compare(0, outer.size(), outer) == 0;
}

std::string refusal(const fs::path& target, const fs::path& current, const fs::path& source) {
    if (!current.empty() && comparable(target) == comparable(current)) {
        return "same";
    }
    if (within(target, current)) {
        return "inside_folder";
    }
    // the folder the game folder is built from is never written: not it, nothing in it, nothing around it
    if (within(target, source) || within(source, target)) {
        return "inside_source";
    }
    // an empty place only: whatever a move that does not end leaves there is then the move's own, and may go
    std::error_code error;
    bool holds_files = fs::exists(target, error) && !fs::is_empty(target, error);
    return holds_files ? "not_empty" : "";
}

long long needed(long long copy_bytes) {
    return copy_bytes + (std::min)(copy_bytes / RESERVE_SHARE, RESERVE_MAX);
}

bool fits(long long copy_bytes, long long free_bytes) {
    return free_bytes < 0 || free_bytes >= needed(copy_bytes);
}

Result discard(const fs::path& target) {
    owned::Record record;
    if (!owned::read(target, record)) {
        return Result::success();  // nothing of ours was made there
    }
    std::vector<std::string> kept;
    Result removed = owned::remove_files(target, kept);
    if (!removed.ok) {
        return removed;
    }
    // parts of files the record did not name yet (a copy cut short before its swap)
    std::vector<fs::path> parts;
    std::error_code error;
    for (auto item = fs::recursive_directory_iterator(target, error); !error && item != fs::end(item);
         item.increment(error)) {
        if (item->is_regular_file(error) && ends_with(item->path().wstring(), staging::PART)) {
            parts.push_back(item->path());
        }
    }
    for (const fs::path& part : parts) {
        disk::remove(part);
    }
    // the folders that are empty now, deepest first; one that still holds anything stays
    std::vector<fs::path> folders;
    for (auto item = fs::recursive_directory_iterator(target, error); !error && item != fs::end(item);
         item.increment(error)) {
        if (item->is_directory(error)) {
            folders.push_back(item->path());
        }
    }
    std::sort(folders.begin(), folders.end(), [](const fs::path& left, const fs::path& right) {
        return left.wstring().size() > right.wstring().size();
    });
    for (const fs::path& folder : folders) {
        RemoveDirectoryW(folder.c_str());
    }
    RemoveDirectoryW(target.c_str());
    return Result::success();
}

}  // namespace relocation
