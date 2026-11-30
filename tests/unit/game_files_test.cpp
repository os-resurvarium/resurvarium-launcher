// Only the game's own files (src/app/owned.h game_path, walk; update.h): a folder that holds the game beside other
// things gives the launcher the game alone; a game folder an older launcher filled with those other things is put
// right without deleting anything a player has only there; a file that cannot be put in place is named with its
// reason. Scratch folders only.
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "../../src/app/disk.h"
#include "../../src/app/files.h"
#include "../../src/app/layout.h"
#include "../../src/app/owned.h"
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

bool present(const fs::path& path) {
    std::error_code error;
    return fs::exists(path, error);
}

void quiet(const char*, long long, long long) {}

// Nothing in these tests may come from a network.
int no_network(const std::string&, const fs::path&, long long, const std::function<bool(long long)>&) {
    return 0;
}

// A folder as players keep it: the game, and beside it things that are theirs.
void make_source(const fs::path& source) {
    write(source / L"launcher.cfg", "language 1");
    write(source / L"survarium_install_script.vdf", "install script");
    write(source / L"uninstall.sus", "uninstall");
    write(source / L"game" / L"resources.00.db", "archive zero");
    write(source / L"game" / L"resources.01.db", "archive one");
    write(source / L"game" / L"binaries" / L"x64" / L"survarium.exe", "the game");
    write(source / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll", "its library");
    write(source / L"game" / L"launcher" / L"index-en.html", "page");
    write(source / L"game" / L"resources" / L"sources" / L"splash_screens" / L"development_engine.png", "picture");
    // DXVK beside the exe, as one player had it: its d3d11.dll without its dxgi.dll breaks the game's swap chain
    write(source / L"game" / L"binaries" / L"x64" / L"d3d11.dll", "MZ DXVK d3d11");
    write(source / L"game" / L"binaries" / L"x64" / L"d3d10core.dll", "MZ DXVK d3d10core");
    write(source / L"game" / L"binaries" / L"x64" / L"survarium_d3d11.log", "DXVK log");
    write(source / L"game" / L"launcher" / L"public" / L"mine.css", "the player's own style");
    // not the game's
    write(source / L"my project" / L"src" / L"main.cpp", "int main() {}");
    write(source / L"my project" / L".git" / L"objects" / L"ab" / L"cdef", "object");
    write(source / L"backup.zip", std::string(4096, 'z'));
    write(source / L"notes.txt", "private");
    write(source / L"game" / L"my save.txt", "beside the archives");
    write(source / L"game" / L"mods" / L"readme.txt", "another folder under game");
    write(source / L"gameplay" / L"drops.options", "unpacked by another tool");
    write(source / L"play.bat", "start");
}

void test_layout(const fs::path& root) {
    for (const char* path : {"launcher.cfg", "survarium_install_script.vdf", "uninstall.sus", "game/resources.00.db",
                             "game/resources.75.db", "GAME/Resources.07.DB", "game/binaries/x64/survarium.exe",
                             "game/binaries/x64/BattlEye/EULA.txt", "game/launcher/public/style.css",
                             "game/resources/sources/splash_screens/development_engine.png"}) {
        expect(owned::game_path(path), std::string("the game's: ") + path);
    }
    for (const char* path : {"notes.txt", "backup.zip", "my project/src/main.cpp", "gameplay/drops.options",
                             "projects/a", "player_input_stats/x", "game/my save.txt", "game/mods/readme.txt",
                             "game/resources.7.db", "game/resources.100.db", "game/resources.aa.db",
                             "game/resources.00.db.bak", "launcher.cfg.bak", "game/binariesx/a", "resources.00.db",
                             "game/binaries/x64/d3d11.dll", "game/binaries/x64/dxgi.dll", "game/binaries/x64/d3d9.dll",
                             "game/binaries/x64/dxvk.conf", "game/binaries/x64/survarium_d3d11.log",
                             "game/launcher/public/a.css", "game/resources/sources/x.png", "game/resources.76.db"}) {
        expect(!owned::game_path(path), std::string("not the game's: ") + path);
    }
    fs::path source = root / L"Mixed";
    make_source(source);
    std::string found;
    for (const file_list::Entry& entry : owned::walk(source)) {
        found += entry.path + (entry.keep ? "(keep) " : " ");
    }
    expect(found == "game/binaries/x64/survarium.exe game/binaries/x64/vostok_scaleform.dll game/launcher/index-en.html "
                    "game/resources.00.db game/resources.01.db game/resources/sources/splash_screens/development_engine.png "
                    "launcher.cfg(keep) survarium_install_script.vdf uninstall.sus ",
           "from a folder with the game and other things, exactly the game's files are taken: " + found);
}

update::Request request_for(const fs::path& source, const fs::path& folder) {
    update::Request request;
    request.source = source;
    request.folder = folder;
    return request;
}

void test_setup_takes_the_game_only(const fs::path& root) {
    fs::path source = root / L"Mixed";
    fs::path folder = root / L"Launcher" / L"Survarium";
    files::Hashes hashes(root / L"hashes.txt");
    std::atomic<bool> cancel{false};
    update::Summary summary;
    Result done = update::run(request_for(source, folder), hashes, no_network, quiet, cancel, summary);
    owned::Record record;
    owned::read(folder, record);
    expect(done.ok && present(folder / L"game" / L"resources.00.db") && present(folder / L"launcher.cfg") &&
               !present(folder / L"my project") && !present(folder / L"backup.zip") && !present(folder / L"notes.txt") &&
               !present(folder / L"gameplay") && !present(folder / L"game" / L"mods") && record.files.size() == 9,
           "a setup links the game and nothing else, and records only that (" + std::to_string(record.files.size()) +
               " files): " + done.detail);
    expect(present(source / L"notes.txt") && present(source / L"my project" / L"src" / L"main.cpp"),
           "the folder it was built from still has everything");
    expect(!present(folder / L"game" / L"binaries" / L"x64" / L"d3d11.dll") &&
               !present(folder / L"game" / L"binaries" / L"x64" / L"survarium_d3d11.log"),
           "DXVK's d3d11.dll and its log beside the exe stay out (they are on no list of the game's files)");
    expect(summary.note.find("differ in size from the final release's") != std::string::npos,
           "game files of another size are taken and named in the log: " + summary.note);
}

// The state an older launcher left: files that are not the game's, in the game folder and in its record.
void test_cleanup(const fs::path& root) {
    fs::path source = root / L"Mixed";
    fs::path folder = root / L"Launcher" / L"Survarium";
    owned::Record record;
    owned::read(folder, record);
    // a hard link with a second name in the source
    fs::create_directories(folder / L"my project" / L"src");
    CreateHardLinkW((folder / L"my project" / L"src" / L"main.cpp").c_str(),
                    (source / L"my project" / L"src" / L"main.cpp").c_str(), nullptr);
    // an identical copy
    write(folder / L"backup.zip", std::string(4096, 'z'));
    // a copy the player changed since
    write(folder / L"notes.txt", "private, and edited here");
    // a file whose source is gone: the only one left
    write(folder / L"only here.txt", "the last copy");
    // an unfinished part that is a link, and one whose source is gone
    CreateHardLinkW(staging::part_of(folder / L"play2.txt").c_str(), (source / L"notes.txt").c_str(), nullptr);
    write(staging::part_of(folder / L"gone" / L"lost.bin"), "a part with no source");
    // a file that was in the record and is already gone from the folder
    for (const char* path : {"my project/src/main.cpp", "backup.zip", "notes.txt", "only here.txt", "play2.txt",
                             "gone/lost.bin", "vanished.txt"}) {
        record.files.insert(path);
    }
    write(source / L"play2.txt", "private");  // the same bytes as notes.txt, under the part's own name
    owned::write(folder, record);

    files::Hashes hashes(root / L"hashes.txt");
    std::atomic<bool> cancel{false};
    update::Pending pending;
    update::inspect(request_for(source, folder), hashes, quiet, cancel, pending);
    expect(pending.removals == 7, "the check counts what is not the game's: " + std::to_string(pending.removals));

    update::Summary summary;
    Result done = update::run(request_for(source, folder), hashes, no_network, quiet, cancel, summary);
    expect(done.ok, "the next update puts the folder right: " + done.detail);
    expect(!present(folder / L"my project") && present(source / L"my project" / L"src" / L"main.cpp") &&
               core::read_file(source / L"my project" / L"src" / L"main.cpp") == "int main() {}",
           "a link whose other name is in the source goes, with its folders; the source's file is untouched");
    expect(!present(folder / L"backup.zip") && present(source / L"backup.zip"), "an identical copy goes");
    expect(core::read_file(folder / L"notes.txt") == "private, and edited here",
           "a copy that was changed since stays as it is");
    expect(core::read_file(folder / L"only here.txt") == "the last copy",
           "a file the source no longer has stays: it may be the only one");
    expect(!present(staging::part_of(folder / L"play2.txt")) && core::read_file(source / L"notes.txt") == "private",
           "an unfinished part that is a link goes");
    expect(present(staging::part_of(folder / L"gone" / L"lost.bin")), "an unfinished part without a source stays");
    owned::read(folder, record);
    expect(record.files.size() == 9 && record.files.count("game/resources.00.db") == 1 &&
               record.files.count("notes.txt") == 0 && record.files.count("only here.txt") == 0,
           "the record names the game's files again and nothing else: " + std::to_string(record.files.size()));
    expect(summary.taken_out == 4 && summary.left == 3 && summary.note.find("gone/lost.bin") != std::string::npos,
           "the log says how many went and how many stayed, and names the first that stayed: " + summary.note);
    expect(present(folder / L"game" / L"resources.00.db") &&
               disk::link_count(folder / L"game" / L"resources.00.db") == 2,
           "the game's own files are where they were");
    update::inspect(request_for(source, folder), hashes, quiet, cancel, pending);
    expect(pending.removals == 0 && pending.files == 0, "and the next check finds nothing left to do");
}

// The state launcher 1.2.1 leaves when its swap fails every time: the record names everything that lay in the folder
// it built from, every file waits as an unfinished part (a hard link), nothing is in place. The next launcher's
// first run must end with the game's files in place and nothing else, without the player doing anything. When 1.2.1's
// staging itself failed (a link it could not make), the parts are there and the record names none of them.
void test_a_stuck_folder_of_the_older_launcher(const fs::path& root, bool recorded) {
    std::wstring case_name = recorded ? L"Stuck" : L"StuckUnrecorded";
    fs::path source = root / case_name;
    make_source(source);
    fs::path folder = root / (case_name + L"Launcher") / L"Survarium";
    owned::Record record;
    record.source = source;
    std::error_code error;
    int source_files = 0;
    for (auto item = fs::recursive_directory_iterator(source, error); !error && item != fs::end(item); item.increment(error)) {
        if (!item->is_regular_file(error)) {
            continue;
        }
        source_files++;
        fs::path relative = fs::relative(item->path(), source, error);
        fs::path part = staging::part_of(folder / relative);
        fs::create_directories(part.parent_path());
        CreateHardLinkW(part.c_str(), item->path().c_str(), nullptr);
        if (recorded) {
            record.files.insert(relative.generic_string());
        }
    }
    owned::write(folder, record);

    files::Hashes hashes(root / (case_name + L"_hashes.txt"));
    std::atomic<bool> cancel{false};
    update::Summary summary;
    Result done = update::run(request_for(source, folder), hashes, no_network, quiet, cancel, summary);
    int parts_left = 0;
    int files_now = 0;
    for (auto item = fs::recursive_directory_iterator(folder, error); !error && item != fs::end(item); item.increment(error)) {
        if (item->is_regular_file(error)) {
            files_now++;
            std::wstring name = item->path().filename().wstring();
            parts_left += name.size() > wcslen(staging::PART) && name.rfind(staging::PART) == name.size() - wcslen(staging::PART);
        }
    }
    owned::read(folder, record);
    // the game's 9 files and the launcher's own record: nothing else
    expect(done.ok && parts_left == 0 && files_now == 10 && record.files.size() == 9 &&
               present(folder / L"game" / L"binaries" / L"x64" / L"survarium.exe") && !present(folder / L"my project") &&
               !present(folder / L"gameplay") && !present(folder / L"notes.txt") && !present(folder / L"game" / L"mods"),
           std::string(recorded ? "" : "(no record) ") + "one run over the stuck folder: the game in place, nothing " +
               "else, no parts (" + std::to_string(files_now) +
               " files, " + std::to_string(parts_left) + " parts, " + std::to_string(summary.taken_out) + " taken out, " +
               std::to_string(summary.left) + " left): " + done.detail);
    int source_now = 0;
    for (auto item = fs::recursive_directory_iterator(source, error); !error && item != fs::end(item); item.increment(error)) {
        source_now += item->is_regular_file(error) ? 1 : 0;
    }
    expect(source_now == source_files && core::read_file(source / L"notes.txt") == "private" &&
               core::read_file(source / L"my project" / L"src" / L"main.cpp") == "int main() {}",
           "the folder it was built from has every file it had, unchanged");
}

// A file that cannot be put in place fails the whole swap, changes nothing, and is named with its reason: here the
// name the swap needs for the old file is taken by a folder that cannot be cleared.
void test_a_failed_write_names_its_file(const fs::path& root) {
    fs::path source = root / L"Named";
    make_source(source);
    fs::path folder = root / L"NamedLauncher" / L"Survarium";
    files::Hashes hashes(root / L"hashes_named.txt");
    std::atomic<bool> cancel{false};
    update::Summary summary;
    Result done = update::run(request_for(source, folder), hashes, no_network, quiet, cancel, summary);
    expect(done.ok, "the first setup: " + done.detail);
    // a new file under the old name (not a write through the link): the folder's file must be replaced
    std::error_code error;
    fs::remove(source / L"game" / L"resources.01.db", error);
    write(source / L"game" / L"resources.01.db", "archive one, a newer and longer one");
    fs::path blocked = folder / L"game" / L"resources.01.db";
    write(fs::path(blocked.wstring() + staging::OLD) / L"in the way.txt", "x");
    done = update::run(request_for(source, folder), hashes, no_network, quiet, cancel, summary);
    expect(!done.ok && done.problem == "write" && done.subject == "game/resources.01.db" && !done.reason.empty() &&
               done.detail.find("game/resources.01.db") != std::string::npos,
           "the failure names the file and carries a reason (" + done.subject + ", " + done.reason + "): " + done.detail);
    expect(core::read_file(blocked) == "archive one", "nothing was changed: the folder still holds the old file");
    fs::remove_all(fs::path(blocked.wstring() + staging::OLD), error);
    done = update::run(request_for(source, folder), hashes, no_network, quiet, cancel, summary);
    expect(done.ok && core::read_file(blocked) == "archive one, a newer and longer one",
           "once the way is free the same update goes in: " + done.detail);
    expect(disk::write_reason(ERROR_SHARING_VIOLATION) == "in_use" && disk::write_reason(ERROR_ACCESS_DENIED) == "denied" &&
               disk::write_reason(ERROR_FILENAME_EXCED_RANGE) == "too_long" && disk::write_reason(ERROR_DISK_FULL) == "full" &&
               disk::write_reason(ERROR_GEN_FAILURE) == "other",
           "Windows' errors as the page's reasons");
}

// A file the launcher copies (launcher.cfg: the game writes it) is never put in place as a link, not even from an
// unfinished part that is one: the game would write into the source's file.
void test_a_linked_part_is_never_a_copy(const fs::path& root) {
    fs::path source = root / L"Copied";
    make_source(source);
    fs::path folder = root / L"CopiedLauncher" / L"Survarium";
    files::Hashes hashes(root / L"hashes_copied.txt");
    std::atomic<bool> cancel{false};
    update::Summary summary;
    Result done = update::run(request_for(source, folder), hashes, no_network, quiet, cancel, summary);
    std::error_code error;
    fs::remove(folder / L"launcher.cfg", error);
    CreateHardLinkW(staging::part_of(folder / L"launcher.cfg").c_str(), (source / L"launcher.cfg").c_str(), nullptr);
    Result again = update::run(request_for(source, folder), hashes, no_network, quiet, cancel, summary);
    expect(done.ok && again.ok && disk::link_count(folder / L"launcher.cfg") == 1 &&
               disk::link_count(source / L"launcher.cfg") == 1 && core::read_file(folder / L"launcher.cfg") == "language 1",
           "launcher.cfg is a copy of its own, the linked part was not reused: " + again.detail);
}

// Every file the launcher writes into its game folder, named by the writers' own constants and functions.
std::vector<std::string> launchers_own_files() {
    std::vector<std::string> files = {runtime_files::PROXY,       runtime_files::ORIGINAL,
                                      runtime_files::CONFIG,      runtime_files::TEST_CONFIG,
                                      core::narrow(owned::RECORD), core::narrow(owned::LOCK),
                                      core::narrow(staging::JOURNAL)};
    for (const char* game_file : {"launcher.cfg", "game/resources.00.db", "game/binaries/x64/survarium.exe",
                                  runtime_files::PROXY}) {
        fs::path target = fs::u8path(game_file);
        // waiting for the swap, the old file during it, a file being written (disk::write_whole) or copied (disk::place)
        for (fs::path temporary : {staging::part_of(target), fs::path(target.wstring() + staging::OLD),
                                   fs::path(target.wstring()) += layout::NEW, fs::path(target.wstring()) += layout::COPY}) {
            files.push_back(temporary.generic_u8string());
        }
    }
    return files;
}

// The launcher's own files are its own: never the game's (but the proxy, which carries the game DLL's name), and the
// clean-up of files that are not the game's never touches one. The first 1.3.0 candidate took runtime.cfg out of the
// record at every check (the source has no such file) and wrote it back at every Play: a loop, and an uninstall that
// would have left it behind.
void test_the_launchers_own_files(const fs::path& root) {
    for (const std::string& file : launchers_own_files()) {
        expect(owned::launcher_path(file) && owned::game_path(file) == (file == runtime_files::PROXY),
               "the launcher's own, not the game's: " + file);
    }
    for (const char* path : {"game/resources.76.db", "game/resources.99.db"}) {
        expect(!owned::game_path(path) && !owned::launcher_path(path),
               std::string("a package slot is mounted, never a file of either: ") + path);
    }
    fs::path source = root / L"Own";
    make_source(source);
    // the source even holds copies with the same bytes: a clean-up that took them for foreign files would delete them
    write(source / L"game" / L"binaries" / L"x64" / L"runtime_selftest.cfg", "self-test settings");
    fs::path folder = root / L"OwnLauncher" / L"Survarium";
    update::Request request = request_for(source, folder);
    update::Extra original;
    original.entry.path = runtime_files::ORIGINAL;
    original.from = runtime_files::PROXY;
    update::Extra proxy;
    proxy.entry.path = runtime_files::PROXY;
    proxy.bytes = "the proxy";
    request.extras = {original, proxy};
    files::Hashes hashes(root / L"hashes_own.txt");
    std::atomic<bool> cancel{false};
    update::Summary summary;
    Result done = update::run(request, hashes, no_network, quiet, cancel, summary);
    runtime_files::Config config;
    Result written = runtime_files::write(folder, config);  // what every Play does
    fs::path x64 = fs::path(L"game") / L"binaries" / L"x64";
    write(source / x64 / L"runtime.cfg", core::read_file(folder / x64 / L"runtime.cfg"));
    write(folder / L"game" / L"binaries" / L"x64" / L"runtime_selftest.cfg", "self-test settings");
    owned::Record record;
    owned::read(folder, record);
    record.files.insert(runtime_files::TEST_CONFIG);
    owned::write(folder, record);
    // Steam's DLL gone from the source: the folder keeps the original it has (wanted_files leaves it out of the list)
    std::error_code error;
    fs::remove(source / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll", error);
    std::vector<std::string> own = {runtime_files::PROXY, runtime_files::ORIGINAL, runtime_files::CONFIG,
                                    runtime_files::TEST_CONFIG};
    for (int round = 1; round <= 2; round++) {
        update::Pending pending;
        update::inspect(request, hashes, quiet, cancel, pending);
        expect(done.ok && written.ok && pending.removals == 0,
               "check " + std::to_string(round) + ": the launcher's own files are nothing to take out (" +
                   std::to_string(pending.removals) + "): " + done.detail);
        Result again = update::run(request, hashes, no_network, quiet, cancel, summary);
        owned::read(folder, record);
        bool all_kept = true;
        for (const std::string& file : own) {
            all_kept = all_kept && present(folder / fs::u8path(file)) && record.files.count(file) == 1;
        }
        expect(again.ok && summary.taken_out == 0 && summary.left == 0 &&
                   summary.note.find("not the game's") == std::string::npos && all_kept,
               "update " + std::to_string(round) + ": each stays in the folder and in the record (" +
                   std::to_string(summary.taken_out) + " taken out, " + std::to_string(summary.left) + " left) " +
                   again.detail + summary.note);
    }
    expect(core::read_file(folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll") == "the proxy" &&
               core::read_file(folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform_orig.dll") == "its library",
           "the proxy and the original are the launcher's, unchanged");
}

}  // namespace

int main() {
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path root = fs::path(temp) / (L"resurvarium_game_files_test_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    fs::remove_all(root, error);
    fs::create_directories(root);
    test_layout(root);
    test_setup_takes_the_game_only(root);
    test_cleanup(root);
    test_a_stuck_folder_of_the_older_launcher(root, true);
    test_a_stuck_folder_of_the_older_launcher(root, false);
    test_a_failed_write_names_its_file(root);
    test_the_launchers_own_files(root);
    test_a_linked_part_is_never_a_copy(root);
    fs::remove_all(root, error);
    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
