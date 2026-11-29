// Brings the launcher's own game folder to a release: a first setup, an update and a repair are the same job.
#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "file_list.h"
#include "files.h"
#include "result.h"
#include "staging.h"

namespace update {

// Bytes for checking, copying and download; files for linking and swapping.
using Report = std::function<void(const char* stage, long long done, long long total)>;

// Our own files the signed list does not name: the runtime's proxy and the original it forwards to.
struct Extra {
    file_list::Entry entry;
    std::string bytes;  // empty: take `from`, a file of the source
    std::string from;
};

struct Request {
    std::filesystem::path source;  // only ever read
    std::filesystem::path folder;
    const file_list::List* list = nullptr;  // null (offline): the source's files as they are
    std::vector<Extra> extras;  // win over a plain game entry of the same path, lose to a "!" one
    bool full = false;  // Repair: the hash cache is not trusted
    bool allow_links = true;
    std::function<bool()> game_running;  // the game locks its DLLs, so the swap waits
};

struct Pending {
    bool claimed = false;
    int files = 0;
    int removals = 0;
    std::string first;  // the first file to put in place or take out: with the counts, what the work is about
    long long download_bytes = 0;
    long long copy_bytes = 0;
    bool linked = true;
    long long free_bytes = -1;  // -1: unknown
    // A moved source leaves the folder's links holding the old data: `own_bytes` the folder now holds on its own
    bool source_moved = false;
    bool source_gone = false;
    bool record_stale = false;
    std::filesystem::path recorded_source;
    long long own_bytes = 0;
};

struct Summary {
    int taken_out = 0;  // files that were never the game's, removed from the game folder (the source still has them)
    int left = 0;       // such files left where they are: the launcher could not prove the source still has them
    int linked = 0;
    int copied = 0;
    int downloaded = 0;
    int written = 0;
    int removed = 0;
    std::string note;
};

// Read only. Also finds stale copies (a link Steam's own update broke, a copy where a link is possible) to relink.
Result inspect(const Request& request, files::Hashes& hashes, const Report& report, const std::atomic<bool>& cancel,
               Pending& pending);

Result run(const Request& request, files::Hashes& hashes, const staging::Fetch& fetch, const Report& report,
           const std::atomic<bool>& cancel, Summary& summary);

}  // namespace update
