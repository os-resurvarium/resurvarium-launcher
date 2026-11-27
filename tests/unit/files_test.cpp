// The signed file list, the folder check and resumed downloads.
// RESURVARIUM_ONLINE_PACKAGE="<host> <path> <size> <sha256>" adds a real download of a live package.
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <sstream>

#include "../../src/app/file_list.h"
#include "../../src/app/files.h"
#include "../../src/app/net.h"
#include "../../src/app/staging.h"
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

bool parses(const std::string& text) {
    file_list::List list;
    std::string error;
    return file_list::parse(text, list, error);
}

}  // namespace

int main() {
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path root = fs::path(temp) / L"resurvarium_files_test";
    fs::remove_all(root);
    fs::create_directories(root / L"data");
    SetEnvironmentVariableW(L"LOCALAPPDATA", (root / L"data").c_str());  // never the player's own launcher data
    fs::path game = root / L"Survarium";

    std::string base = "base https://dl.example.org/game/\n";
    std::string text = "# list\n" + base + line("exe", "game/binaries/x64/survarium.exe") + line("archive", "game/a b.db") +
                       line("language 1", "launcher.cfg", "?") + line("proxy", "game/binaries/x64/proxy.dll", "!") +
                       "-game/old.db\n";
    file_list::List list;
    std::string error;
    expect(file_list::parse(text, list, error) && list.entries.size() == 5 && list.entries[1].path == "game/a b.db",
           "a list parses");
    expect(list.entries[2].keep && !list.entries[0].keep, "a ? line is kept, not compared");
    expect(list.entries[3].kind == file_list::Kind::ours && list.entries[4].kind == file_list::Kind::removed &&
               list.entries[4].path == "game/old.db",
           "! is one of ours, - a removal");
    for (const char* bad : {"../x", "/x", "c:/x", "game\\x", "game//x", "game/./x", "game/", "game/x.", "game/x ",
                            "a:stream"}) {
        expect(!parses(base + line("x", bad)), std::string("refused path ") + bad);
    }
    expect(!parses(base + "-../x\n"), "a removal outside the folder is refused");
    expect(!parses(base + line("x", "game/A.db") + line("y", "game/a.db")), "a path named twice (any case) is refused");
    expect(!parses(base + line("x", "x") + "-x\n"), "a path both written and removed is refused");
    expect(!parses(line("x", "x")), "a list without base is refused");
    expect(!parses(base + base + line("x", "x")), "two bases are refused");
    expect(!parses("base http://dl.example.org/\n" + line("x", "x")), "a plain http base is refused");
    expect(!parses(base + "abc 1 x\n"), "a short hash is refused");
    expect(!parses(base + "*" + line("x", "x")), "an unknown marker is refused");
    expect(!parses(base + core::sha256_hex("x") + " 99999999999999 x\n"), "an absurd size is refused");

    std::atomic<bool> stop{false};
    auto quiet = [](long long, long long) {};
    files::Hashes hashes(root / L"data" / L"hashes.txt");
    file_list::List plain;
    file_list::parse(base + line("exe", "game/binaries/x64/survarium.exe") + line("archive", "game/a b.db") +
                         line("language 1", "launcher.cfg", "?"),
                     plain, error);
    expect(files::differing(game, plain, hashes, quiet, stop).size() == 3, "an empty folder lacks every file");
    write(game / L"game" / L"binaries" / L"x64" / L"survarium.exe", "exe");
    write(game / L"game" / L"a b.db", "archive");
    write(game / L"launcher.cfg", "language 7");
    expect(files::differing(game, plain, hashes, quiet, stop).empty(),
           "a matching folder (the player's own launcher.cfg stays)");
    long long read = 0;
    files::Hashes again(root / L"data" / L"hashes.txt");
    files::differing(game, plain, again, [&](long long done, long long) { read = done; }, stop);
    expect(read == 0, "the second check comes from the remembered hashes (nothing read)");
    Sleep(20);
    write(game / L"game" / L"a b.db", "ARCHIVE");  // same size, other bytes, a new time
    auto differ = files::differing(game, plain, again, quiet, stop);
    expect(differ.size() == 1 && differ[0].path == "game/a b.db", "a changed file of the same size is found");
    read = 0;
    files::differing(game, plain, again, [&](long long done, long long) { read = done; }, stop, true);
    expect(read == 10, "a repair reads every file again");
    write(game / L"game" / L"a b.db.resurvarium-part", "arc");
    expect(staging::remaining(game, differ) == 4, "a partial download counts what it already has");

    // .invalid never resolves (RFC 6761): the download fails without asking a real server
    fs::remove(game / L"game" / L"a b.db.resurvarium-part");
    Result fetched = staging::download(game, "https://download.invalid/no-such-folder/", differ[0], staging::network(),
                                       [](long long) { return true; });
    expect(!fetched.ok && fetched.problem == "download", "a file that cannot be downloaded fails as 'download'");
    std::printf("     (%s)\n", fetched.detail.c_str());
    expect(core::read_file(game / L"game" / L"a b.db") == "ARCHIVE", "a failed download leaves the old file");

    // a partial file that is a hard link to another file (Steam's) is never written into
    fs::path steam = root / L"steam" / L"linked.db";
    write(steam, "STEAM");
    fs::path linked_part = game / L"game" / L"linked.db.resurvarium-part";
    expect(CreateHardLinkW(linked_part.c_str(), steam.c_str(), nullptr) != 0, "a partial file linked to a game file");
    file_list::Entry release;
    release.path = "game/linked.db";
    release.size = 7;
    release.sha256 = core::sha256_hex("RELEASE");
    expect(staging::remaining(game, {release}) == 7, "a linked partial file counts as nothing downloaded");
    staging::Fetch fake = [](const std::string&, const fs::path& file, long long offset,
                             const std::function<bool(long long)>& on_data) {
        std::ofstream(file, std::ios::binary | std::ios::app) << std::string("RELEASE").substr(offset);
        on_data(7);
        return offset > 0 ? 206 : 200;
    };
    Result fresh = staging::download(game, "https://download.invalid/", release, fake, [](long long) { return true; });
    expect(fresh.ok && core::read_file(linked_part) == "RELEASE", "the linked partial file is replaced by the download");
    expect(core::read_file(steam) == "STEAM", "the game file behind the link is never written into");

    // a real resumed download: stopped after ~3 MB, then continued from the partial file. The package is named by
    // RESURVARIUM_ONLINE_PACKAGE="<host> <path> <size> <sha256>"; without it the test is skipped.
    char package[512] = "";
    GetEnvironmentVariableA("RESURVARIUM_ONLINE_PACKAGE", package, sizeof(package));
    std::istringstream described(package);
    std::string host_name;
    std::string path_name;
    long long size = 0;
    std::string sha;
    bool named = bool(described >> host_name >> path_name >> size >> sha) && size > (3 << 20);
    std::wstring host(host_name.begin(), host_name.end());
    std::wstring path(path_name.begin(), path_name.end());
    fs::path part = root / L"package.part";
    int first = !named ? -1
                       : net::download_to(host, path, part, 0,
                                          [](long long bytes) { return bytes < (3 << 20); });
    if (first == -1) {
        std::printf("skip the download test: RESURVARIUM_ONLINE_PACKAGE is not set\n");
    } else if (first == 0) {
        std::printf("skip the download test: the host is not reachable\n");
    } else {
        long long have = static_cast<long long>(fs::file_size(part));
        expect(first == 200 && have > 0 && have < size, "the first part stops early");
        int second = net::download_to(host, path, part, have, [](long long) { return true; });
        expect(second == 206, "the rest comes as a range (206)");
        expect(static_cast<long long>(fs::file_size(part)) == size && core::sha256_hex(core::read_file(part)) == sha,
               "the resumed file is whole and its SHA-256 matches");
    }
    fs::remove_all(root);
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
