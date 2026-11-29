#include "staging.h"

#include <windows.h>

#include <algorithm>
#include <sstream>

#include "../core.h"
#include "disk.h"
#include "files.h"
#include "net.h"

namespace fs = std::filesystem;

namespace staging {

namespace {

constexpr int ATTEMPTS = 3;  // per file: a dropped connection resumes where it stopped

// One journal line: R = replaced (the old file steps aside), A = added (no old file), D = deleted.
struct Step {
    char kind = 'A';
    std::string path;
};

fs::path with_suffix(const fs::path& target, const wchar_t* suffix) {
    fs::path out = target;
    out += suffix;
    return out;
}

bool present(const fs::path& file) {
    return GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES;
}

fs::path target_in(const fs::path& folder, const std::string& path) {
    return (folder / fs::u8path(path)).make_preferred();
}

std::string journal_text(const std::vector<Step>& steps) {
    std::string text = "# Resurvarium: a file swap in progress (staging.h); the launcher undoes it if it finds this\n";
    for (const Step& step : steps) {
        text += std::string(1, step.kind) + " " + step.path + "\n";
    }
    return text;
}

bool read_journal(const fs::path& file, std::vector<Step>& steps) {
    std::istringstream lines(core::read_file(file));
    std::string line;
    while (std::getline(lines, line)) {
        if (line.size() < 3 || line[0] == '#' || line[1] != ' ' || std::string("RAD").find(line[0]) == std::string::npos) {
            continue;
        }
        Step step{line[0], line.substr(2)};
        if (file_list::safe_path(step.path)) {
            steps.push_back(step);
        }
    }
    return !steps.empty();
}

bool forward(const fs::path& folder, const Step& step) {
    fs::path target = target_in(folder, step.path);
    fs::path old = with_suffix(target, OLD);
    if (step.kind == 'R' || step.kind == 'D') {
        if (!disk::rename(target, old)) {
            return false;
        }
    }
    return step.kind == 'D' || disk::rename(with_suffix(target, PART), target);
}

// Idempotent: undoes a finished or a half-done step.
bool backward(const fs::path& folder, const Step& step) {
    fs::path target = target_in(folder, step.path);
    fs::path part = with_suffix(target, PART);
    fs::path old = with_suffix(target, OLD);
    if (present(old)) {
        if (present(target) && !disk::rename(target, part)) {
            return false;
        }
        return disk::rename(old, target);
    }
    if (step.kind == 'A' && present(target) && !present(part)) {
        return disk::rename(target, part);
    }
    return true;
}

bool undo(const fs::path& folder, const std::vector<Step>& steps, size_t count) {
    bool all = true;
    for (size_t index = count; index-- > 0;) {
        all = backward(folder, steps[index]) && all;
    }
    return all;
}

// Each old name was made by a journal step, so it is ours alone.
void remove_old_files(const fs::path& folder) {
    std::error_code error;
    for (auto entry = fs::recursive_directory_iterator(folder, error); !error && entry != fs::end(entry);
         entry.increment(error)) {
        std::wstring name = entry->path().filename().wstring();
        size_t suffix = wcslen(OLD);
        if (name.size() > suffix && name.compare(name.size() - suffix, suffix, OLD) == 0) {
            disk::remove(entry->path());
        }
    }
}

}  // namespace

fs::path part_of(const fs::path& target) {
    return with_suffix(target, PART);
}

// A partial file that is a hard link shares another file (Steam's): it is never resumed.
static long long partial_bytes(const fs::path& part) {
    long long have = files::size_of(part);
    return have > 0 && disk::link_count(part) <= 1 ? have : 0;
}

Fetch network() {
    return [](const std::string& url, const fs::path& file, long long offset,
              const std::function<bool(long long)>& on_data) {
        std::wstring host;
        std::wstring path;
        if (!net::split_url(url, host, path)) {
            return 0;
        }
        return net::download_to(host, path, file, offset, on_data);
    };
}

Result download(const fs::path& folder, const std::string& base, const file_list::Entry& entry, const Fetch& fetch,
                const std::function<bool(long long)>& on_bytes) {
    fs::path part = part_of(files::target_of(folder, entry));
    std::error_code ignored;
    fs::create_directories(part.parent_path(), ignored);
    std::string error;
    bool stop = false;
    for (int attempt = 1; attempt <= ATTEMPTS && !stop; attempt++) {
        if (files::size_of(part) >= 0 && disk::link_count(part) > 1) {
            disk::remove(part);  // only this name goes: writing through the link would change the other file
        }
        long long have = (std::max)(files::size_of(part), 0LL);
        if (have > entry.size) {
            disk::remove(part);
            have = 0;
        }
        int status = 206;
        if (have < entry.size) {
            status = fetch(base + entry.sha256, part, have, [&](long long size) {
                stop = !on_bytes((std::min)(size, entry.size));
                return !stop;
            });
        }
        if (stop) {
            return Result::stopped();
        }
        long long got = files::size_of(part);
        if (got == entry.size) {
            if (files::hash_file(part, [](long long) { return true; }) == entry.sha256) {
                return Result::success();
            }
            disk::remove(part);  // a partial file of an older version: start over
            error = entry.path + ": the download does not match the signed SHA-256";
        } else {
            error = entry.path + ": download failed (HTTP " + std::to_string(status) + ", " + std::to_string(got) +
                    " of " + std::to_string(entry.size) + " bytes)";
        }
        Sleep(static_cast<DWORD>(500 * attempt));
    }
    return Result::failure("download", error);
}

long long remaining(const fs::path& folder, const std::vector<file_list::Entry>& entries) {
    long long bytes = 0;
    for (const file_list::Entry& entry : entries) {
        long long have = partial_bytes(part_of(files::target_of(folder, entry)));
        bytes += entry.size - (have <= entry.size ? have : 0);
    }
    return bytes;
}

Result swap(const fs::path& folder, const std::vector<Change>& changes,
            const std::function<void(long long, long long)>& progress) {
    std::vector<Step> steps;
    for (const Change& change : changes) {
        fs::path target = target_in(folder, change.path);
        if (change.remove) {
            if (present(target)) {
                steps.push_back({'D', change.path});
            }
            continue;
        }
        if (!present(part_of(target))) {
            return Result::failure("write", "the staged file of " + change.path + " is missing");
        }
        steps.push_back({present(target) ? 'R' : 'A', change.path});
    }
    if (steps.empty()) {
        return Result::success();
    }
    fs::path journal = folder / JOURNAL;
    if (present(journal)) {
        return Result::failure("write", "an earlier interrupted update is not undone yet (recover first)");
    }
    remove_old_files(folder);  // leftovers of an earlier finished swap would block the renames
    Result written = disk::write_whole(journal, journal_text(steps));
    if (!written.ok) {
        return written;
    }
    long long total = static_cast<long long>(steps.size());
    for (size_t index = 0; index < steps.size(); index++) {
        if (!forward(folder, steps[index])) {
            DWORD code = GetLastError();
            // undo this step and every one before it; the journal stays until that succeeded
            if (undo(folder, steps, index + 1)) {
                disk::remove(journal);
            }
            Result failed = Result::failure("write", "cannot put " + steps[index].path + " in place (" +
                                                         disk::windows_error(code) + "): nothing was changed");
            failed.subject = steps[index].path;  // the page names the file and why, not a guess at the culprit
            failed.reason = disk::write_reason(code);
            return failed;
        }
        progress(static_cast<long long>(index) + 1, total);
    }
    // from here the new release stands: the journal goes first, then the old files
    disk::remove(journal);
    remove_old_files(folder);
    return Result::success();
}

bool recover(const fs::path& folder, std::string& note) {
    fs::path journal = folder / JOURNAL;
    if (present(journal)) {
        std::vector<Step> steps;
        read_journal(journal, steps);
        if (!undo(folder, steps, steps.size())) {
            note = "an interrupted update could not be undone yet (" + disk::windows_error(GetLastError()) +
                   "): a file is held; the launcher tries again at its next check";
            return false;
        }
        disk::remove(journal);
        note = "an interrupted update was undone (" + std::to_string(steps.size()) + " files back as they were)";
    }
    std::error_code error;
    if (fs::is_directory(folder, error)) {
        remove_old_files(folder);
    }
    return true;
}

}  // namespace staging
