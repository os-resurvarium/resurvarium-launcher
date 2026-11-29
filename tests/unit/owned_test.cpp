// The launcher's own game folder from a fake Steam copy; after every step Steam's folder must be unchanged.
#include <windows.h>
#include <objbase.h>

#include <cstdio>
#include <fstream>
#include <map>

#include "../../runtime/core/settings.h"
#include "../../src/app/disk.h"
#include "../../src/app/owned.h"
#include "../../src/app/prepare.h"
#include "../../src/app/release.h"
#include "../../src/app/runtime_files.h"
#include "../../src/app/self_install.h"
#include "../../src/app/staging.h"
#include "../../src/app/uninstall.h"
#include "../../src/app/update.h"
#include "../../src/app/version.h"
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

std::string line(const std::string& data, const std::string& path, const std::string& marker = "") {
    return marker + core::sha256_hex(data) + " " + std::to_string(data.size()) + " " + path + "\n";
}

// Every file of a folder: content hash, size, write time, attributes (link counts may grow: that is a hard link).
std::map<std::string, std::string> snapshot(const fs::path& folder) {
    std::map<std::string, std::string> files;
    for (const auto& item : fs::recursive_directory_iterator(folder)) {
        if (!item.is_regular_file()) {
            continue;
        }
        WIN32_FILE_ATTRIBUTE_DATA data{};
        GetFileAttributesExW(item.path().c_str(), GetFileExInfoStandard, &data);
        files[core::narrow(fs::relative(item.path(), folder).wstring())] =
            core::sha256_hex(core::read_file(item.path())) + " " + std::to_string(item.file_size()) + " " +
            std::to_string(data.ftLastWriteTime.dwLowDateTime) + std::to_string(data.ftLastWriteTime.dwHighDateTime) +
            " " + std::to_string(data.dwFileAttributes);
    }
    return files;
}

// A download host in a local folder: each file under its SHA-256 name, resumable; counts its calls.
struct Host {
    fs::path folder;
    int calls = 0;
    bool cancel_midway = false;

    void serve(const std::string& data) { write(folder / core::widen(core::sha256_hex(data)), data); }

    staging::Fetch fetch() {
        return [this](const std::string& url, const fs::path& file, long long offset,
                      const std::function<bool(long long)>& on_data) {
            calls++;
            std::string name = url.substr(url.rfind('/') + 1);
            std::string data = core::read_file(folder / core::widen(name));
            if (data.empty()) {
                return 404;
            }
            std::ofstream out(file, std::ios::binary | (offset > 0 ? std::ios::app : std::ios::trunc));
            long long at = offset;
            while (at < static_cast<long long>(data.size())) {
                long long chunk = (std::min)(static_cast<long long>(data.size()) - at, 4LL);
                out.write(data.data() + at, static_cast<std::streamsize>(chunk));
                at += chunk;
                out.flush();
                if (!on_data(at) || (cancel_midway && at >= 4)) {
                    return offset > 0 ? 206 : 200;
                }
            }
            return offset > 0 ? 206 : 200;
        };
    }
};

const std::string ORIGINAL_DLL = "the game's own vostok_scaleform.dll";

std::vector<update::Extra> test_extras(const std::string& proxy) {
    update::Extra original;
    original.entry.path = runtime_files::ORIGINAL;
    original.entry.sha256 = core::sha256_hex(ORIGINAL_DLL);
    original.from = runtime_files::PROXY;
    update::Extra ours;
    ours.entry.path = runtime_files::PROXY;
    ours.bytes = proxy;
    return {original, ours};
}

update::Request request_for(const fs::path& steam, const fs::path& folder, const file_list::List* list,
                            const std::string& proxy) {
    update::Request request;
    request.source = steam;
    request.folder = folder;
    request.list = list;
    request.extras = test_extras(proxy);
    return request;
}

void quiet(const char*, long long, long long) {}

}  // namespace

int run_tests();

int main() {
    try {
        return run_tests();
    } catch (const std::exception& error) {
        std::printf("FAIL an exception: %s\n", error.what());
        return 1;
    }
}

int run_tests() {
    setvbuf(stdout, nullptr, _IONBF, 0);  // every line out at once, even if a step crashes
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        std::printf("FAIL COM did not start\n");
        return 1;
    }
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path root = fs::path(temp) / L"resurvarium_owned_test";
    fs::remove_all(root);
    fs::path steam = root / L"steamapps" / L"common" / L"Survarium";
    fs::path folder = root / L"Resurvarium" / L"Survarium";
    write(steam / L"game" / L"binaries" / L"x64" / L"survarium.exe", "exe 0.69d");
    write(steam / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll", ORIGINAL_DLL);
    write(steam / L"game" / L"resources.00.db", std::string(300000, 'r'));
    write(steam / L"game" / L"resources.09.db", "steam's read-only file");
    // as a real file carries it: NTFS sets the archive flag (a backup tools' flag) on a file that gains a hard link
    SetFileAttributesW((steam / L"game" / L"resources.09.db").c_str(), FILE_ATTRIBUTE_READONLY | FILE_ATTRIBUTE_ARCHIVE);
    write(steam / L"launcher.cfg", "language 1");
    write(steam / L"game_log.txt", "a played install's log");
    const auto steam_before = snapshot(steam);
    auto steam_untouched = [&](const std::string& after) {
        auto now = snapshot(steam);
        expect(now == steam_before, "Steam's folder untouched after " + after);
        for (const auto& [path, state] : now) {
            if (steam_before.count(path) == 0 || steam_before.at(path) != state) {
                std::printf("     changed: %s %s (was %s)\n", path.c_str(), state.c_str(),
                            steam_before.count(path) ? steam_before.at(path).c_str() : "missing");
            }
        }
    };
    std::atomic<bool> cancel{false};
    files::Hashes hashes(root / L"hashes.txt");
    Host host{root / L"host"};
    fs::create_directories(host.folder);

    // a first setup without a list: hard links, launcher.cfg copied, the runtime's two files
    update::Request first = request_for(steam, folder, nullptr, "proxy v1");
    update::Pending pending;
    update::inspect(first, hashes, quiet, cancel, pending);
    expect(!pending.claimed && pending.files == 6, "a check before setup: not ours, 6 files to place");
    update::Summary summary;
    Result done = update::run(first, hashes, host.fetch(), quiet, cancel, summary);
    expect(done.ok, "setup from Steam's copy: " + done.detail);
    expect(summary.linked == 4 && summary.copied == 1 && summary.written == 1,
           "4 files linked, launcher.cfg copied, the proxy written (" + std::to_string(summary.linked) + "/" +
               std::to_string(summary.copied) + "/" + std::to_string(summary.written) + ")");
    expect(disk::link_count(folder / L"game" / L"resources.00.db") == 2 &&
               disk::link_count(folder / L"launcher.cfg") == 1,
           "the archive is a hard link, the player's settings file a copy");
    expect(core::read_file(folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll") == "proxy v1" &&
               core::read_file(folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform_orig.dll") == ORIGINAL_DLL,
           "the proxy in place of the DLL, the original beside it");
    expect(!fs::exists(folder / L"game_log.txt"), "a played install's log is not taken");
    owned::Record record;
    expect(owned::read(folder, record) && record.files.size() == 6 && record.source == steam,
           "the record names the 6 files and the source");
    steam_untouched("setup");
    update::inspect(first, hashes, quiet, cancel, pending);
    expect(pending.claimed && pending.files == 0, "a check after setup: nothing left");

    // an update from a signed list: a patched archive, a file of ours, a removal, a hosted file
    std::string archive_v2(300000, 'R');
    host.serve(archive_v2);
    host.serve("new mode package");
    std::string game_lines = "base https://host.test/files/\n" + line("exe 0.69d", "game/binaries/x64/survarium.exe") +
                             line(ORIGINAL_DLL, "game/binaries/x64/vostok_scaleform.dll");
    std::string rest = line("steam's read-only file", "game/resources.09.db") + line("language 1", "launcher.cfg", "?") +
                       line("new mode package", "game/resources.80.db", "!");
    file_list::List list;
    std::string error;
    expect(file_list::parse(game_lines + line(archive_v2, "game/resources.00.db") + rest, list, error),
           "a list whose game file Steam's copy lacks parses");
    host.calls = 0;
    done = update::run(request_for(steam, folder, &list, "proxy v1"), hashes, host.fetch(), quiet, cancel, summary);
    expect(!done.ok && done.problem == "game_files" && done.count == 1 && done.subject == "game/resources.00.db" &&
               done.detail.find("game/resources.00.db") != std::string::npos && host.calls == 0 &&
               disk::link_count(folder / L"game" / L"resources.00.db") == 2,
           "a game file the source lacks is never downloaded: it is counted and named, by path");
    std::string text = game_lines + line(archive_v2, "game/resources.00.db", "!") + rest;
    expect(file_list::parse(text, list, error), "the release's list parses");
    update::Request second = request_for(steam, folder, &list, "proxy v1");
    done = update::run(second, hashes, host.fetch(), quiet, cancel, summary);
    expect(done.ok && summary.downloaded == 2, "update: the patched archive and our file downloaded: " + done.detail);
    expect(core::read_file(folder / L"game" / L"resources.00.db") == archive_v2 &&
               disk::link_count(folder / L"game" / L"resources.00.db") == 1,
           "the patched archive replaced the link with a file of its own");
    expect(core::read_file(folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll") == "proxy v1",
           "the list's plain line for the DLL does not undo the proxy");
    steam_untouched("an update that replaced a linked file");
    std::string removal = text + "-game/resources.80.db\n";
    removal.erase(removal.find(line("new mode package", "game/resources.80.db", "!")),
                  line("new mode package", "game/resources.80.db", "!").size());
    file_list::List later;
    expect(file_list::parse(removal, later, error), "a later list with a removal parses");
    update::Request third = request_for(steam, folder, &later, "proxy v1");
    done = update::run(third, hashes, host.fetch(), quiet, cancel, summary);
    expect(done.ok && summary.removed == 1 && !fs::exists(folder / L"game" / L"resources.80.db"),
           "a '-' line removes the file from the launcher's folder");
    owned::read(folder, record);
    expect(record.files.count("game/resources.80.db") == 0, "... and from the record");

    // a swap that fails: a file held open (the game) -> nothing changes, the staged parts stay
    auto folder_before = snapshot(folder);
    HANDLE held = CreateFileW((folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll").c_str(),
                              GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    update::Request fourth = request_for(steam, folder, &later, "proxy v2");
    host.calls = 0;
    done = update::run(fourth, hashes, host.fetch(), quiet, cancel, summary);
    expect(!done.ok && done.problem == "write", "a held file stops the swap: " + done.detail);
    expect(snapshot(folder).size() == folder_before.size() + 1 &&
               core::read_file(folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll") == "proxy v1",
           "the folder is as before (plus the staged part)");
    CloseHandle(held);
    done = update::run(fourth, hashes, host.fetch(), quiet, cancel, summary);
    expect(done.ok && core::read_file(folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll") == "proxy v2",
           "once the file is free the same update goes in");
    steam_untouched("a failed and a retried swap");

    // a game that runs: the update waits, staged
    update::Request running = request_for(steam, folder, &later, "proxy v3");
    running.game_running = [] { return true; };
    done = update::run(running, hashes, host.fetch(), quiet, cancel, summary);
    expect(!done.ok && done.problem == "game_running", "a running game holds the swap back");
    expect(core::read_file(folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll") == "proxy v2",
           "... and nothing changed");

    // a swap cut short by a power loss: the journal is undone at the next run
    fs::path dll = folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll";
    fs::path added = folder / L"game" / L"new.db";
    write(staging::part_of(dll), "proxy v9");
    write(added, "added by the cut-short swap");  // an 'A' step that finished
    disk::rename(dll, fs::path(dll.wstring() + staging::OLD));  // an 'R' step half done: old aside, new not in
    write(folder / staging::JOURNAL, "# test\nR game/binaries/x64/vostok_scaleform.dll\nA game/new.db\n");
    std::string note;
    expect(staging::recover(folder, note), "recover: " + note);
    expect(core::read_file(dll) == "proxy v2" && !fs::exists(added) && fs::exists(staging::part_of(added)) &&
               !fs::exists(folder / staging::JOURNAL),
           "the old file is back, the added one back to its part name, the journal gone");
    fs::remove(staging::part_of(added));
    fs::remove(staging::part_of(dll));

    // another launcher (another Windows user or session) is swapping in this folder: this one leaves it alone
    {
        owned::Lock other;
        expect(other.take(folder).ok && other.held() && fs::exists(folder / owned::LOCK), "a launcher locks its folder");
        write(folder / staging::JOURNAL, "# test\nA game/new.db\n");
        write(added, "being added by the other launcher");
        update::Request second_launcher = request_for(steam, folder, &later, "proxy v2");
        done = update::run(second_launcher, hashes, host.fetch(), quiet, cancel, summary);
        expect(!done.ok && done.problem == "busy" && fs::exists(folder / staging::JOURNAL) && fs::exists(added),
               "a second launcher's update finds the folder busy and undoes nothing: " + done.detail);
        expect(update::inspect(second_launcher, hashes, quiet, cancel, pending).problem == "busy",
               "... its check says busy too");
        std::vector<std::string> left;
        expect(owned::remove_files(folder, left).problem == "busy" && owned::read(folder, record),
               "... and its removal of the folder");
        fs::remove(folder / staging::JOURNAL);
        fs::remove(added);
    }
    expect(!fs::exists(folder / owned::LOCK), "the lock file goes with its launcher");
    {
        owned::Lock unclaimed;
        expect(unclaimed.take(steam).ok && !unclaimed.held() && !fs::exists(steam / owned::LOCK),
               "a folder that is not the launcher's (here Steam's) gets no lock file");
    }

    // cancel during a download: the folder stays, the partial part resumes next time
    std::string archive_v3(300000, '3');
    host.serve(archive_v3);
    std::string v3 = removal;
    v3.replace(v3.find(line(archive_v2, "game/resources.00.db")), line(archive_v2, "game/resources.00.db").size(),
               line(archive_v3, "game/resources.00.db"));
    file_list::List third_list;
    file_list::parse(v3, third_list, error);
    update::Request fifth = request_for(steam, folder, &third_list, "proxy v2");
    host.cancel_midway = true;
    std::atomic<bool> stop{false};
    done = update::run(fifth, hashes, host.fetch(), [&](const char* stage, long long done_bytes, long long) {
        if (std::string(stage) == "download" && done_bytes >= 4) {
            stop = true;
        }
    }, stop, summary);
    host.cancel_midway = false;
    expect(done.cancelled && core::read_file(folder / L"game" / L"resources.00.db") == archive_v2,
           "a cancelled download leaves the folder as it was");
    long long partial = files::size_of(staging::part_of(folder / L"game" / L"resources.00.db"));
    expect(partial > 0 && partial < 300000, "the partial download stays");
    done = update::run(fifth, hashes, host.fetch(), quiet, cancel, summary);
    expect(done.ok && core::read_file(folder / L"game" / L"resources.00.db") == archive_v3, "... and resumes");
    steam_untouched("a cancelled and resumed update");

    // runtime.cfg: the launcher's text read back by the runtime's own parser
    runtime_files::Config config;
    config.release = 214;
    config.checked = 1764000000;
    config.launcher = root / L"Programs" / L"ResurvariumLauncher.exe";
    config.server = "play.resurvarium.net:65000";
    config.localization = "russian";
    config.packages = {root / L"packages" / L"resurvarium-1-3.db", root / L"packages" / L"Пакет 2.db"};
    config.log = root / L"session" / L"hook.log";
    expect(runtime_files::write(folder, config).ok, "runtime.cfg written");
    runtime::Settings read_back =
        runtime::parse_settings(core::read_file(folder / L"game" / L"binaries" / L"x64" / L"runtime.cfg"));
    std::wstring game_lower = (folder / L"game").wstring();
    for (wchar_t& letter : game_lower) {
        letter = static_cast<wchar_t>(towlower(letter));
    }
    expect(read_back.problems.empty() && read_back.release == 214 && read_back.checked == 1764000000 &&
               read_back.server == L"play.resurvarium.net:65000" && read_back.localization == L"russian" &&
               read_back.mounts.size() == 2 && read_back.mounts[0].first == L"resources.76.db" &&
               read_back.mounts[1].second == config.packages[1].wstring() && !read_back.stale_check &&
               read_back.game_folder == game_lower,
           "the runtime reads what the launcher wrote (stale check off by default)");
    owned::read(folder, record);
    expect(record.files.count(runtime_files::CONFIG) == 1, "runtime.cfg is recorded as the launcher's");

    // prepare: a proven config hands its packages back, so Play writes the same mounts (selftest.txt's key)
    fs::path package = root / L"packages" / L"resurvarium-1-2.db";
    write(package, "package");
    fs::path proof = root / L"selftest.txt";
    write(proof, std::string(LAUNCHER_VERSION) + " proxy " + core::narrow(folder.wstring()) + "\nresurvarium-1-2.db 7\n---\n");
    runtime_files::Config proven = config;
    proven.packages.clear();
    prepare::Outcome outcome = prepare::runtime(folder, proven, {package}, "proxy", proof);
    expect(outcome.packages && proven.packages == std::vector<fs::path>{package},
           "a proven config with packages comes back with them (Play mounts what the check proved)");

    // refused folders
    owned::Record ignored;
    expect(!owned::claim(steam / L"game" / L"ours", steam, ignored).ok, "a folder inside Steam's is refused");
    expect(!owned::claim(root / L"steamapps", steam, ignored).ok, "a folder holding Steam's is refused");
    write(root / L"someone's" / L"file.txt", "not ours");
    expect(!owned::claim(root / L"someone's", steam, ignored).ok, "a folder with other files is refused");

    // copies when links are not possible (another drive; here: links switched off)
    fs::path copied = root / L"Copied";
    update::Request copy = request_for(steam, copied, nullptr, "proxy v1");
    copy.allow_links = false;
    done = update::run(copy, hashes, host.fetch(), quiet, cancel, summary);
    expect(done.ok && summary.linked == 0 && summary.copied == 5 &&
               disk::link_count(copied / L"game" / L"resources.00.db") == 1 &&
               core::read_file(copied / L"game" / L"resources.00.db") == std::string(300000, 'r'),
           "a copied folder: no links, the same content");
    steam_untouched("a copied setup");

    // the lifecycle: every start checks the folder; fast when nothing changed, repairs what did
    long long read_bytes = 0;
    auto counting = [&](const char* stage, long long done_bytes, long long) {
        read_bytes += std::string(stage) == "checking" ? done_bytes : 0;
    };
    ULONGLONG started = GetTickCount64();
    update::Request again = request_for(steam, folder, &third_list, "proxy v2");
    update::inspect(again, hashes, counting, cancel, pending);
    expect(pending.files == 0 && read_bytes == 0 && !pending.source_moved && !pending.source_gone,
           "nothing changed: nothing to do, no file read (" + std::to_string(GetTickCount64() - started) + " ms)");
    // a link replaced by a copy of the same content (a scanner's restore, a copy by hand): linked again
    fs::path launcher_exe = folder / L"game" / L"binaries" / L"x64" / L"survarium.exe";
    write(fs::path(launcher_exe.wstring() + L".tmp"), "exe 0.69d");
    MoveFileExW((launcher_exe.wstring() + L".tmp").c_str(), launcher_exe.c_str(), MOVEFILE_REPLACE_EXISTING);
    update::inspect(again, hashes, quiet, cancel, pending);
    expect(pending.files == 1, "a copy where a link belongs is found");
    done = update::run(again, hashes, host.fetch(), quiet, cancel, summary);
    expect(done.ok && summary.linked == 1 &&
               disk::same_file(launcher_exe, steam / L"game" / L"binaries" / L"x64" / L"survarium.exe"),
           "... and linked to Steam's file again");
    update::Request repair = again;
    repair.full = true;
    done = update::run(repair, hashes, host.fetch(), quiet, cancel, summary);
    expect(done.ok, "a repair reads everything again: " + done.detail);
    steam_untouched("a relink and a repair");

    // Steam updates the game (a new file renamed over the old one: the link breaks), moves it, removes it
    fs::path library_a = root / L"LibraryA" / L"Survarium";  // a Steam copy this test may change, as Steam would
    fs::path library_b = root / L"LibraryB" / L"Survarium";
    fs::create_directories(library_a.parent_path());
    fs::copy(steam, library_a, fs::copy_options::recursive);
    SetFileAttributesW((library_a / L"game" / L"resources.09.db").c_str(), FILE_ATTRIBUTE_NORMAL);
    fs::path life = root / L"Lifecycle";
    update::Request built = request_for(library_a, life, nullptr, "proxy v1");
    done = update::run(built, hashes, host.fetch(), quiet, cancel, summary);
    fs::path steam_archive = library_a / L"game" / L"resources.00.db";
    write(fs::path(steam_archive.wstring() + L".new"), std::string(300001, 'S'));  // Steam's update: new file, renamed
    MoveFileExW((steam_archive.wstring() + L".new").c_str(), steam_archive.c_str(), MOVEFILE_REPLACE_EXISTING);
    update::inspect(built, hashes, quiet, cancel, pending);
    expect(pending.files == 1, "Steam's update broke a link: the folder's old file is found");
    done = update::run(built, hashes, host.fetch(), quiet, cancel, summary);
    expect(done.ok && disk::same_file(life / L"game" / L"resources.00.db", steam_archive),
           "... and the folder takes Steam's new file (a link again)");
    file_list::List pinned;
    file_list::parse("base https://host.test/files/\n" + line(std::string(300001, 'S'), "game/resources.00.db"),
                     pinned, error);
    write(fs::path(steam_archive.wstring() + L".new"), std::string(300002, 'T'));
    MoveFileExW((steam_archive.wstring() + L".new").c_str(), steam_archive.c_str(), MOVEFILE_REPLACE_EXISTING);
    update::Request listed = request_for(library_a, life, &pinned, "proxy v1");
    update::inspect(listed, hashes, quiet, cancel, pending);
    expect(pending.files == 0, "with a list, a Steam file the release does not name is not taken");
    fs::path copied_steam = root / L"LibraryC" / L"Survarium";
    fs::create_directories(copied_steam.parent_path());
    fs::copy(steam, copied_steam, fs::copy_options::recursive);
    SetFileAttributesW((copied_steam / L"game" / L"resources.09.db").c_str(), FILE_ATTRIBUTE_NORMAL);
    fs::path copied_again = root / L"CopiedAgain";
    fs::path copied_archive = copied_again / L"game" / L"resources.00.db";
    update::Request copies = request_for(copied_steam, copied_again, nullptr, "proxy v1");
    copies.allow_links = false;
    done = update::run(copies, hashes, host.fetch(), quiet, cancel, summary);
    write(copied_steam / L"game" / L"resources.00.db", std::string(300000, 'u'));  // same size, a new time
    update::inspect(copies, hashes, quiet, cancel, pending);
    done = update::run(copies, hashes, host.fetch(), quiet, cancel, summary);
    expect(pending.files == 1 && done.ok && core::read_file(copied_archive) == std::string(300000, 'u'),
           "a copied folder takes a changed Steam file again (its size or time differs)");

    fs::create_directories(library_b.parent_path());
    update::run(built, hashes, host.fetch(), quiet, cancel, summary);  // the folder takes Steam's last update
    fs::copy(library_a, library_b, fs::copy_options::recursive);  // Steam moves the game: copies, then deletes
    fs::remove_all(library_a);
    update::Request moved = request_for(library_b, life, nullptr, "proxy v1");
    moved.allow_links = false;  // as if Library B were on another drive
    update::inspect(moved, hashes, quiet, cancel, pending);
    expect(pending.source_moved && !pending.source_gone && pending.files == 0 && pending.own_bytes > 300000,
           "moved to another drive: a rebuild is offered, the folder now holds its own copy, nothing copied back (" +
               std::to_string(pending.source_moved) + std::to_string(pending.source_gone) + " " +
               std::to_string(pending.files) + " " + std::to_string(pending.own_bytes) + ")");
    update::Request gone = request_for(library_a, life, nullptr, "proxy v1");
    update::inspect(gone, hashes, quiet, cancel, pending);
    expect(pending.source_gone && !pending.source_moved && pending.files == 0,
           "removed from Steam: the folder plays on as it is");
    update::Request reachable = request_for(library_b, life, nullptr, "proxy v1");
    update::inspect(reachable, hashes, quiet, cancel, pending);
    expect(pending.record_stale && pending.files > 0, "moved where links reach: the folder links to the new copy");
    done = update::run(reachable, hashes, host.fetch(), quiet, cancel, summary);
    owned::read(life, record);
    expect(done.ok && record.source == library_b &&
               disk::same_file(life / L"game" / L"resources.00.db", library_b / L"game" / L"resources.00.db"),
           "... relinked, the record names the new source");
    fs::path rebuilt = root / L"LibraryB" / L"Resurvarium";
    done = update::run(request_for(library_b, rebuilt, nullptr, "proxy v1"), hashes, host.fetch(), quiet, cancel,
                       summary);
    std::vector<std::string> left_behind;
    expect(done.ok && owned::remove_files(life, left_behind).ok && !fs::exists(life / L"game"),
           "a rebuild beside the new copy, then the old folder removed");
    steam_untouched("Steam's own updates and moves of another copy");

    // uninstall: the original back, the launcher's files gone, the player's own file stays, Steam untouched
    self_install::Places places;
    places.program_folder = root / L"Programs";
    places.start_menu = root / L"StartMenu";
    places.desktop = root / L"Desktop";
    places.uninstall_key = L"Software\\ResurvariumTests\\Uninstall\\Resurvarium";
    fs::path download = root / L"Downloads" / L"ResurvariumLauncher.exe";
    write(download, "MZ a launcher without a version resource");
    expect(self_install::install(places, download, "1.2.0").ok, "self-install into test places");
    expect(fs::exists(places.program_folder / self_install::EXE_NAME) && fs::exists(places.desktop / L"Resurvarium.lnk"),
           "the exe and its shortcuts are in place");
    HKEY key = nullptr;
    expect(RegOpenKeyExW(HKEY_CURRENT_USER, places.uninstall_key.c_str(), 0, KEY_READ, &key) == ERROR_SUCCESS,
           "the uninstall entry exists");
    RegCloseKey(key);
    fs::path data = root / L"data";
    write(data / L"launcher.cfg", "settings");
    write(data / L"packages" / L"resurvarium-1-3.db", "package");
    write(folder / L"survarium_logs" / L"mine.zip", "the player's own file");
    expect(runtime_files::restore(folder).ok, "restore: the original DLL back under its name");
    expect(core::read_file(folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform.dll") == ORIGINAL_DLL &&
               !fs::exists(folder / L"game" / L"binaries" / L"x64" / L"vostok_scaleform_orig.dll") &&
               !fs::exists(folder / L"game" / L"binaries" / L"x64" / L"runtime.cfg"),
           "... the proxy and runtime.cfg gone");
    std::vector<std::string> notes;
    fs::path installed = places.program_folder / self_install::EXE_NAME;
    done = uninstall::run(places, installed, folder, data, false, notes);
    expect(done.ok, "uninstall: " + done.detail);
    expect(fs::exists(folder / L"survarium_logs" / L"mine.zip") && !fs::exists(folder / L"game") &&
               !fs::exists(folder / owned::RECORD),
           "the launcher's files are gone, the player's own file stays");
    expect(!fs::exists(data) && !fs::exists(places.desktop / L"Resurvarium.lnk") &&
               RegOpenKeyExW(HKEY_CURRENT_USER, places.uninstall_key.c_str(), 0, KEY_READ, &key) != ERROR_SUCCESS,
           "data folder, shortcuts and uninstall entry gone");
    expect(fs::exists(installed), "the running exe is left for remove_after_exit");
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\ResurvariumTests");
    steam_untouched("uninstall");
    expect(release::older("1.2.9", "1.2.10") && !release::older("1.3.0", "1.2.10") && !release::older("1.2", "1.2.0"),
           "dotted versions compare number by number");

    SetFileAttributesW((steam / L"game" / L"resources.09.db").c_str(), FILE_ATTRIBUTE_NORMAL);
    fs::remove_all(root);
    CoUninitialize();
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
