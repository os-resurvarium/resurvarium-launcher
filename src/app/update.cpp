#include "update.h"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

#include "../core.h"
#include "disk.h"
#include "owned.h"

namespace fs = std::filesystem;

namespace update {

namespace {

enum class Method { local, bytes, network };

struct Work {
    file_list::Entry entry;
    Method method = Method::network;
    fs::path local;
    const std::string* bytes = nullptr;
    bool copy = false;  // a "?" file, or a source on another drive
};

std::string folded(std::string path) {
    std::transform(path.begin(), path.end(), path.begin(), [](unsigned char letter) {
        return static_cast<char>(std::tolower(letter));
    });
    return path;
}

fs::path in(const fs::path& folder, const std::string& relative) {
    return (folder / fs::u8path(relative)).make_preferred();
}

file_list::List wanted_files(const Request& request, std::map<std::string, const Extra*>& extra_of) {
    file_list::List wanted;
    if (request.list) {
        wanted = *request.list;
    } else {
        wanted.entries = owned::walk(request.source);
    }
    std::map<std::string, size_t> index_of;
    for (size_t index = 0; index < wanted.entries.size(); index++) {
        index_of[folded(wanted.entries[index].path)] = index;
    }
    for (const Extra& extra : request.extras) {
        bool no_source = extra.bytes.empty() && files::size_of(in(request.source, extra.from)) < 0;
        if (no_source && files::size_of(in(request.folder, extra.entry.path)) >= 0) {
            continue;  // Steam's copy is gone: keep the file the folder has
        }
        file_list::Entry entry = extra.entry;
        entry.kind = file_list::Kind::ours;
        entry.size = extra.bytes.empty() ? files::size_of(in(request.source, extra.from))
                                         : static_cast<long long>(extra.bytes.size());
        if (entry.sha256.empty() && !extra.bytes.empty()) {
            entry.sha256 = core::sha256_hex(extra.bytes);
        }
        auto found = index_of.find(folded(entry.path));
        if (found == index_of.end()) {
            index_of[folded(entry.path)] = wanted.entries.size();
            wanted.entries.push_back(entry);
        } else if (wanted.entries[found->second].kind != file_list::Kind::ours) {
            wanted.entries[found->second] = entry;  // a signed "!" line wins over our built-in file
        } else {
            continue;
        }
        extra_of[folded(entry.path)] = &extra;
    }
    return wanted;
}

std::vector<std::string> removals(const fs::path& folder, const file_list::List& wanted) {
    std::vector<std::string> paths;
    for (const file_list::Entry& entry : wanted.entries) {
        if (entry.kind == file_list::Kind::removed && GetFileAttributesW(in(folder, entry.path).c_str()) !=
                                                          INVALID_FILE_ATTRIBUTES) {
            paths.push_back(entry.path);
        }
    }
    return paths;
}

// One of our files may come from any source file with its content (the original DLL under its old name).
fs::path local_source(const Request& request, const file_list::Entry& entry, const Extra* extra,
                      files::Hashes& hashes, const std::function<bool(long long)>& on_bytes) {
    std::vector<fs::path> candidates;
    if (extra) {
        candidates.push_back(in(request.source, extra->from));
    } else if (entry.kind == file_list::Kind::game) {
        candidates.push_back(in(request.source, entry.path));
    } else {
        for (const file_list::Entry& file : owned::walk(request.source)) {
            if (file.size == entry.size) {
                candidates.push_back(in(request.source, file.path));
            }
        }
    }
    for (const fs::path& candidate : candidates) {
        if (files::size_of(candidate) != entry.size) {
            continue;
        }
        if (entry.sha256.empty() || hashes.of(candidate, on_bytes) == entry.sha256) {
            return candidate;
        }
    }
    return {};
}

// What makes a game folder usable is that its files are the release's, by size and hash: the files that are not are
// named, and the player is told to choose a complete game folder to repair from.
Result game_files_problem(const fs::path& source, const std::vector<std::string>& paths) {
    std::string shown;
    for (size_t index = 0; index < paths.size() && index < 5; index++) {
        shown += (shown.empty() ? "" : ", ") + paths[index];
    }
    std::string more = paths.size() > 5 ? " and " + std::to_string(paths.size() - 5) + " more" : "";
    Result result = Result::failure("game_files", std::to_string(paths.size()) + " game file(s) are missing or differ from " +
                                                      "the release's in " + core::narrow(source.wstring()) + ": " + shown +
                                                      more);
    result.count = static_cast<int>(paths.size());
    result.subject = paths[0];
    return result;
}

Result plan(const Request& request, const std::vector<file_list::Entry>& needed,
            const std::map<std::string, const Extra*>& extra_of, bool links, files::Hashes& hashes,
            const Report& report, const std::atomic<bool>& cancel, std::vector<Work>& works) {
    long long total = 0;
    for (const file_list::Entry& entry : needed) {
        total += entry.size;
    }
    long long done = 0;
    std::vector<std::string> unverified;  // game files no folder here holds as the release lists them
    for (const file_list::Entry& entry : needed) {
        auto found = extra_of.find(folded(entry.path));
        const Extra* extra = found == extra_of.end() ? nullptr : found->second;
        Work work{entry};
        if (extra && !extra->bytes.empty()) {
            work.method = Method::bytes;
            work.bytes = &extra->bytes;
        } else {
            long long before = done;
            work.local = local_source(request, entry, extra, hashes, [&](long long bytes) {
                done += bytes;
                report("checking", (std::min)(done, total), total);
                return !cancel;
            });
            done = before + entry.size;
            if (cancel) {
                return Result::stopped();
            }
            work.method = work.local.empty() ? Method::network : Method::local;
            work.copy = entry.keep || !links;
            if (extra && work.local.empty()) {
                unverified.push_back(extra->from);
                continue;
            }
        }
        // the game itself comes only from the player's own files: a release hosts our files and "?" settings files
        bool hosted = entry.kind != file_list::Kind::game || entry.keep;
        if (work.method == Method::network && (!request.list || request.list->base.empty() || !hosted)) {
            unverified.push_back(entry.path);
            continue;
        }
        works.push_back(work);
    }
    return unverified.empty() ? Result::success() : game_files_problem(request.source, unverified);
}

Result check_space(const Request& request, const std::vector<Work>& works) {
    long long needed = 0;
    std::vector<file_list::Entry> downloads;
    for (const Work& work : works) {
        if (work.method == Method::local && work.copy) {
            needed += work.entry.size;
        } else if (work.method == Method::network) {
            downloads.push_back(work.entry);
        } else if (work.method == Method::bytes) {
            needed += work.entry.size;
        }
    }
    needed += staging::remaining(request.folder, downloads);
    long long free = disk::free_bytes(request.folder);
    if (free >= 0 && free < needed) {
        return Result::failure("space", "not enough disk space in " + core::narrow(request.folder.wstring()) + ": " +
                                            std::to_string(needed) + " bytes needed, " + std::to_string(free) + " free");
    }
    return Result::success();
}

bool reusable(const fs::path& part, const file_list::Entry& entry) {
    if (files::size_of(part) != entry.size) {
        return false;
    }
    return entry.sha256.empty() || files::hash_file(part, [](long long) { return true; }) == entry.sha256;
}

Result stage_local(const Request& request, const Work& work, bool& linked, long long& copied, long long copy_total,
                   const Report& report, const std::atomic<bool>& cancel) {
    fs::path part = staging::part_of(in(request.folder, work.entry.path));
    linked = false;
    if (work.copy && reusable(part, work.entry)) {
        copied += work.entry.size;
        return Result::success();
    }
    disk::remove(part);
    long long before = copied;
    Result placed = disk::place(work.local, part, !work.copy, [&](long long bytes) {
        report("copying", before + bytes, copy_total);
        return !cancel;
    }, linked);
    copied = before + (linked ? 0 : work.entry.size);
    return placed;
}

Result stage(const Request& request, std::vector<Work>& works, const staging::Fetch& fetch, const Report& report,
             const std::atomic<bool>& cancel, Summary& summary) {
    long long copy_total = 0;
    int link_total = 0;
    for (const Work& work : works) {
        copy_total += work.method == Method::local && work.copy ? work.entry.size : 0;
        link_total += work.method == Method::local && !work.copy ? 1 : 0;
    }
    long long copied = 0;
    int links = 0;
    for (const Work& work : works) {
        if (cancel) {
            return Result::stopped();
        }
        if (work.method == Method::bytes) {
            Result written = disk::write_whole(staging::part_of(in(request.folder, work.entry.path)), *work.bytes);
            if (!written.ok) {
                return written;
            }
            summary.written++;
        } else if (work.method == Method::local) {
            bool linked = false;
            Result placed = stage_local(request, work, linked, copied, copy_total, report, cancel);
            if (!placed.ok) {
                return placed;
            }
            summary.linked += linked ? 1 : 0;
            summary.copied += linked ? 0 : 1;
            if (linked) {
                report("linking", ++links, link_total);
            }
        }
    }
    std::vector<file_list::Entry> downloads;
    for (const Work& work : works) {
        if (work.method == Method::network) {
            downloads.push_back(work.entry);
        }
    }
    long long total = staging::remaining(request.folder, downloads);
    long long done = 0;
    for (const file_list::Entry& entry : downloads) {
        long long start = staging::remaining(request.folder, {entry});
        Result fetched = staging::download(request.folder, request.list->base, entry, fetch, [&](long long have) {
            report("download", done + (std::max)(0LL, have - (entry.size - start)), total);
            return !cancel;
        });
        if (fetched.cancelled) {
            return fetched;
        }
        if (!fetched.ok) {
            // a game file no folder here could give and the release does not host
            if (entry.kind == file_list::Kind::game) {
                return game_files_problem(request.source, {entry.path});
            }
            return Result::failure("download", fetched.detail);
        }
        done += start;
        summary.downloaded++;
    }
    return Result::success();
}

// Steam renames a new file over the old one on update or verify, which breaks our link: relink to get the space back.
bool stale(const Request& request, const file_list::Entry& entry, const Extra* extra, bool links,
           files::Hashes& hashes, const std::function<bool(long long)>& on_bytes) {
    if (entry.keep || (entry.kind != file_list::Kind::game && !extra)) {
        return false;  // the player's settings file and our downloaded files
    }
    fs::path source = in(request.source, extra ? extra->from : entry.path);
    fs::path target = in(request.folder, entry.path);
    if (files::size_of(source) < 0 || disk::same_file(source, target)) {
        return false;
    }
    if (!entry.sha256.empty()) {
        // a newer Steam file is not taken: the release decides
        return links && files::size_of(source) == entry.size && hashes.of(source, on_bytes) == entry.sha256;
    }
    if (links) {
        return true;  // no list: the source is the truth
    }
    std::error_code error;
    return files::size_of(source) != files::size_of(target) ||
           fs::last_write_time(source, error) != fs::last_write_time(target, error);  // a copy keeps the source's time
}

std::vector<file_list::Entry> needed_files(const Request& request, const file_list::List& wanted,
                                           const std::map<std::string, const Extra*>& extra_of, bool links,
                                           bool with_stale, files::Hashes& hashes, const Report& report,
                                           const std::atomic<bool>& cancel) {
    std::vector<file_list::Entry> needed = files::differing(request.folder, wanted, hashes, [&](long long done,
                                                                                               long long total) {
        report("checking", done, total);
    }, cancel, request.full);
    std::set<std::string> listed;
    for (const file_list::Entry& entry : needed) {
        listed.insert(folded(entry.path));
    }
    for (const file_list::Entry& entry : wanted.entries) {
        if (!with_stale || cancel || entry.kind == file_list::Kind::removed || listed.count(folded(entry.path))) {
            continue;
        }
        auto found = extra_of.find(folded(entry.path));
        const Extra* extra = found == extra_of.end() ? nullptr : found->second;
        if (stale(request, entry, extra, links, hashes, [&](long long) { return !cancel; })) {
            needed.push_back(entry);
        }
    }
    hashes.save();
    return needed;
}

// After Steam moved the game the folder's links keep the old data: what a rebuild beside the new folder frees.
void detect_move(const Request& request, const owned::Record& record, Pending& pending) {
    std::error_code error;
    bool elsewhere = request.source.empty() || !fs::exists(record.source, error) ||
                     !fs::equivalent(record.source, request.source, error);
    elsewhere = elsewhere && !record.source.empty();
    pending.recorded_source = record.source;
    pending.source_gone = elsewhere && files::size_of(request.source / L"game" / L"binaries" / L"x64" /
                                                      L"survarium.exe") < 0;
    pending.source_moved = elsewhere && !pending.source_gone && !pending.linked;
    pending.record_stale = elsewhere && !pending.source_gone && pending.linked;
    if (!pending.source_moved && !pending.source_gone) {
        return;
    }
    for (const std::string& file : record.files) {
        fs::path target = in(request.folder, file);
        if (disk::link_count(target) == 1) {
            pending.own_bytes += (std::max)(files::size_of(target), 0LL);
        }
    }
}

}  // namespace

Result inspect(const Request& request, files::Hashes& hashes, const Report& report, const std::atomic<bool>& cancel,
               Pending& pending) {
    pending = Pending();
    owned::Lock lock;  // read only, but a swap under way would show a half-changed folder
    Result locked = lock.take(request.folder);
    if (!locked.ok) {
        return locked;
    }
    owned::Record record;
    pending.claimed = owned::read(request.folder, record);
    pending.linked = request.allow_links && disk::can_link(request.source, request.folder);
    pending.free_bytes = disk::free_bytes(request.folder);
    std::map<std::string, const Extra*> extra_of;
    file_list::List wanted = wanted_files(request, extra_of);
    std::vector<file_list::Entry> needed;
    if (pending.claimed) {
        detect_move(request, record, pending);
        // no copying back: the player is offered a rebuild instead
        bool with_stale = !pending.source_moved;
        needed = needed_files(request, wanted, extra_of, pending.linked, with_stale, hashes, report, cancel);
        if (cancel) {
            return Result::stopped();
        }
        pending.removals = static_cast<int>(removals(request.folder, wanted).size());
    } else {
        for (const file_list::Entry& entry : wanted.entries) {
            if (entry.kind != file_list::Kind::removed) {
                needed.push_back(entry);
            }
        }
    }
    pending.files = static_cast<int>(needed.size());
    for (const file_list::Entry& entry : needed) {
        bool from_source = files::size_of(in(request.source, entry.path)) == entry.size ||
                           extra_of.count(folded(entry.path)) || entry.kind == file_list::Kind::ours;
        if (!from_source) {
            pending.download_bytes += entry.size;
        } else if (!pending.linked || entry.keep) {
            pending.copy_bytes += entry.size;
        }
    }
    return Result::success();
}

Result run(const Request& request, files::Hashes& hashes, const staging::Fetch& fetch, const Report& report,
           const std::atomic<bool>& cancel, Summary& summary) {
    summary = Summary();
    owned::Lock lock;  // before recover: another launcher's journal is its swap in progress, not a crash
    Result locked = lock.take(request.folder);
    if (!locked.ok) {
        return locked;
    }
    if (!staging::recover(request.folder, summary.note)) {
        return Result::failure("write", summary.note);
    }
    owned::Record record;
    std::error_code error;
    bool was_ours = owned::read(request.folder, record);
    bool same_source = !was_ours || fs::equivalent(record.source, request.source, error);
    Result claimed = owned::claim(request.folder, request.source, record);
    if (!claimed.ok) {
        return claimed;
    }
    if (!lock.held()) {
        locked = lock.take(request.folder);  // the claim has just made the folder ours
        if (!locked.ok) {
            return locked;
        }
    }
    std::map<std::string, const Extra*> extra_of;
    file_list::List wanted = wanted_files(request, extra_of);
    bool links = request.allow_links && disk::can_link(request.source, request.folder);
    std::vector<file_list::Entry> needed =
        needed_files(request, wanted, extra_of, links, same_source || links, hashes, report, cancel);
    if (cancel) {
        return Result::stopped();
    }
    std::vector<std::string> gone = removals(request.folder, wanted);
    std::vector<Work> works;
    Result planned = plan(request, needed, extra_of, links, hashes, report, cancel, works);
    hashes.save();
    if (!planned.ok) {
        return planned;
    }
    Result room = check_space(request, works);
    if (!room.ok) {
        return room;
    }
    Result staged = stage(request, works, fetch, report, cancel, summary);
    if (!staged.ok) {
        return staged;
    }
    if (works.empty() && gone.empty()) {
        return Result::success();
    }
    if (request.game_running && request.game_running()) {
        return Result::failure("game_running", "the game runs from " + core::narrow(request.folder.wstring()) +
                                                   ": the update is ready and goes in once it is closed");
    }
    // the record names a file before it exists, so even a crash right after the swap leaves nothing unrecorded
    for (const Work& work : works) {
        record.files.insert(work.entry.path);
    }
    Result recorded = owned::write(request.folder, record);
    if (!recorded.ok) {
        return recorded;
    }
    std::vector<staging::Change> changes;
    for (const Work& work : works) {
        changes.push_back({work.entry.path, false});
    }
    for (const std::string& path : gone) {
        changes.push_back({path, true});
    }
    Result swapped = staging::swap(request.folder, changes, [&](long long done, long long total) {
        report("swapping", done, total);
    });
    if (!swapped.ok) {
        return swapped;
    }
    for (const std::string& path : gone) {
        record.files.erase(path);
    }
    summary.removed = static_cast<int>(gone.size());
    for (const Work& work : works) {
        if (!work.entry.sha256.empty()) {
            hashes.remember(in(request.folder, work.entry.path), work.entry.sha256);
        }
    }
    hashes.save();
    return owned::write(request.folder, record);
}

}  // namespace update
