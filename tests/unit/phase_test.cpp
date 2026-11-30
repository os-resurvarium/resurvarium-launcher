// Only a game folder the game cannot start from blocks Play (src/app/phase.h): a failed update leaves Play open on the
// previous release the swap kept whole, game files a signed list names but no folder here holds are named and leave
// Play open, the same work starts by itself once per launcher start. Scratch folders only.
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "../../src/app/files.h"
#include "../../src/app/owned.h"
#include "../../src/app/phase.h"
#include "../../src/app/runtime_files.h"
#include "../../src/app/staging.h"
#include "../../src/app/update.h"
#include "../../src/core.h"

namespace fs = std::filesystem;

namespace {

int failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failures += ok ? 0 : 1;
}

void write(const fs::path& path, const std::string& data) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << data;
}

void quiet(const char*, long long, long long) {}

int no_network(const std::string&, const fs::path&, long long, const std::function<bool(long long)>&) {
    return 0;
}

phase::Facts set_up_folder() {
    phase::Facts facts;
    facts.folder_known = facts.source_has_game = facts.claimed = facts.build_ok = true;
    return facts;
}

void test_the_rule() {
    phase::Facts facts = set_up_folder();
    expect(phase::of(facts) == "ready", "a complete folder: ready");
    facts.work_pending = true;
    facts.may_repair = true;
    expect(phase::of(facts) == "update", "work that may start by itself: update (the repair runs)");
    facts.may_repair = false;
    facts.startable = true;
    expect(phase::of(facts) == "ready", "work that cannot start by itself on a folder the game starts from: Play open");
    facts.startable = false;
    expect(phase::of(facts) == "update", "the exe, the proxy or the original missing: Play blocked, Update offered");
    facts = set_up_folder();
    facts.build_ok = false;
    expect(phase::of(facts) == "wrong_build", "a wrong build blocks Play");
    facts = set_up_folder();
    facts.claimed = false;
    facts.busy = true;
    expect(phase::of(facts) == "busy", "another launcher holding the folder reads as busy, never as setup");
    facts.busy = false;
    expect(phase::of(facts) == "setup", "a folder not set up yet: setup");
    expect(!phase::may_start_by_itself(false, false, false, true) && phase::may_start_by_itself(true, false, false, true) &&
               phase::may_start_by_itself(false, false, false, false) && !phase::may_start_by_itself(false, true, false, false),
           "while a newer launcher is offered no game-folder job starts by itself (its update comes first); a click may");
    phase::Repairs repairs;
    expect(repairs.allow("3 0 game/resources.01.db") && !repairs.allow("3 0 game/resources.01.db") &&
               repairs.allow("1 0 game/binaries/x64/vostok_scaleform.dll"),
           "the same pending work starts by itself once per launcher start, other work once too");
}

update::Request request_for(const fs::path& source, const fs::path& folder, const file_list::List* list) {
    update::Request request;
    request.source = source;
    request.folder = folder;
    request.list = list;
    update::Extra original;
    original.entry.path = runtime_files::ORIGINAL;
    original.from = runtime_files::PROXY;
    update::Extra proxy;
    proxy.entry.path = runtime_files::PROXY;
    proxy.bytes = "the proxy";
    request.extras = {original, proxy};
    return request;
}

// What check.cpp asks of a folder after a check, with no repair allowed (it failed, or ran once already).
std::string phase_after(const update::Request& request, files::Hashes& hashes) {
    std::atomic<bool> cancel{false};
    update::Pending pending;
    update::inspect(request, hashes, quiet, cancel, pending);
    phase::Facts facts = set_up_folder();
    facts.work_pending = pending.files > 0 || pending.removals > 0;
    facts.startable = runtime_files::in_place(request.folder);
    return phase::of(facts);
}

void make_source(const fs::path& source) {
    write(source / L"launcher.cfg", "language 1");
    write(source / L"game" / L"resources.00.db", "archive zero");
    write(source / L"game" / L"resources.01.db", "archive one");
    write(source / L"game" / L"binaries" / L"x64" / L"survarium.exe", "the game");
    write(source / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll", "its library");
}

// No list (today): a swap that fails keeps the previous release whole; Play stays open on it.
void test_a_failed_update_leaves_play_open(const fs::path& root) {
    fs::path source = root / L"Plain";
    fs::path folder = root / L"PlainLauncher" / L"Survarium";
    make_source(source);
    files::Hashes hashes(root / L"hashes_plain.txt");
    std::atomic<bool> cancel{false};
    update::Summary summary;
    Result done = update::run(request_for(source, folder, nullptr), hashes, no_network, quiet, cancel, summary);
    expect(done.ok && runtime_files::in_place(folder), "the first setup: " + done.detail);
    std::error_code error;
    fs::remove(source / L"game" / L"resources.01.db", error);
    write(source / L"game" / L"resources.01.db", "archive one, newer");
    fs::path blocked = folder / L"game" / L"resources.01.db";
    write(fs::path(blocked.wstring() + staging::OLD) / L"in the way.txt", "x");  // the swap cannot move the old file
    done = update::run(request_for(source, folder, nullptr), hashes, no_network, quiet, cancel, summary);
    expect(!done.ok && done.problem == "write", "the update fails: " + done.detail);
    expect(core::read_file(blocked) == "archive one" && runtime_files::in_place(folder),
           "the folder is still the previous release, whole");
    expect(phase_after(request_for(source, folder, nullptr), hashes) == "ready",
           "Play stays open on it (the failure is shown, not retried at every check)");
    expect(runtime_files::proxy_current(folder, core::sha256_hex("the proxy")) &&
               !runtime_files::proxy_current(folder, core::sha256_hex("a newer proxy")),
           "the runtime's self-test waits for this launcher's own proxy (an older one fails it for nothing)");
    fs::remove(folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform_orig.dll", error);
    expect(phase_after(request_for(source, folder, nullptr), hashes) == "update",
           "without the original DLL the game cannot start: Play blocked, Update offered");
    fs::remove_all(fs::path(blocked.wstring() + staging::OLD), error);
}

// A signed list names a game file no folder here holds as listed: it is counted and named, Play stays open.
void test_with_a_signed_list(const fs::path& root) {
    fs::path source = root / L"Listed";
    fs::path folder = root / L"ListedLauncher" / L"Survarium";
    make_source(source);
    file_list::List list;
    list.base = "https://example.org/game/";
    for (const char* path : {"game/resources.00.db", "game/resources.01.db", "game/binaries/x64/survarium.exe",
                             "game/binaries/x64/vostok_scaleform.dll"}) {
        file_list::Entry entry;
        entry.path = path;
        std::string bytes = core::read_file(source / fs::u8path(path));
        entry.size = static_cast<long long>(bytes.size());
        entry.sha256 = core::sha256_hex(bytes);
        list.entries.push_back(entry);
    }
    files::Hashes hashes(root / L"hashes_listed.txt");
    std::atomic<bool> cancel{false};
    update::Summary summary;
    Result done = update::run(request_for(source, folder, &list), hashes, no_network, quiet, cancel, summary);
    expect(done.ok, "the setup from a complete folder: " + done.detail);
    // the release now lists another resources.01.db than any folder here has
    list.entries[1].sha256 = core::sha256_hex("archive one, the release's");
    list.entries[1].size = 26;
    done = update::run(request_for(source, folder, &list), hashes, no_network, quiet, cancel, summary);
    expect(!done.ok && done.problem == "game_files" && done.count == 1 && done.subject == "game/resources.01.db",
           "the game file is counted and named: " + done.detail);
    expect(phase_after(request_for(source, folder, &list), hashes) == "ready",
           "Play stays open on the folder the game starts from");
}

}  // namespace

int main() {
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path root = fs::path(temp) / (L"resurvarium_phase_test_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    fs::remove_all(root, error);
    fs::create_directories(root);
    test_the_rule();
    test_a_failed_update_leaves_play_open(root);
    test_with_a_signed_list(root);
    fs::remove_all(root, error);
    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
