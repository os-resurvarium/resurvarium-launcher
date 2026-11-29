// Moving the game folder (src/app/relocation.h): where it may go, the room it needs, and what is cleaned up after a
// move that did not end. Scratch folders only.
#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "../../src/app/owned.h"
#include "../../src/app/relocation.h"
#include "../../src/app/staging.h"

namespace fs = std::filesystem;

namespace {

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += ok ? 0 : 1;
}

void write(const fs::path& path, const std::string& data) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << data;
}

void test_places(const fs::path& root) {
    fs::path source = root / L"Library" / L"Survarium";
    fs::path current = root / L"Resurvarium" / L"Survarium";
    write(source / L"launcher.cfg", "x");
    write(current / L"launcher.cfg", "x");
    fs::path empty = root / L"Empty";
    fs::create_directories(empty);
    expect(relocation::target_of(empty, true) == empty &&
               relocation::target_of(root, false) == root / L"Survarium",
           "an empty folder is the target itself, any other gets a Survarium folder inside");
    expect(relocation::target_of(fs::path(L"E:\\"), true) == fs::path(L"E:\\Survarium") &&
               relocation::target_of(root.root_path(), true) == root.root_path() / L"Survarium",
           "a drive's root, even an empty one, always gets a Survarium folder inside");
    expect(relocation::within(current / L"game", current) && relocation::within(current, current) &&
               !relocation::within(root / L"Resurvarium2", root / L"Resurvarium") &&
               relocation::within(root / L"RESURVARIUM" / L"survarium" / L".." / L"Survarium", current) &&
               !relocation::within(current, fs::path()),
           "inside: the folder itself and below it, whatever the letter case or dots; a like-named neighbour is not");
    expect(relocation::refusal(empty, current, source).empty() &&
               relocation::refusal(root / L"New" / L"Survarium", current, source).empty(),
           "an empty folder and a folder that does not exist yet are allowed");
    expect(relocation::refusal(current, current, source) == "same" &&
               relocation::refusal(root / L"resurvarium" / L"SURVARIUM", current, source) == "same",
           "the current game folder is refused as the same place");
    expect(relocation::refusal(current / L"inner", current, source) == "inside_folder",
           "a place inside the current game folder is refused");
    expect(relocation::refusal(source, current, source) == "inside_source" &&
               relocation::refusal(source / L"game" / L"new", current, source) == "inside_source" &&
               relocation::refusal(root / L"Library", current, source) == "inside_source",
           "the folder the game folder is built from, a place inside it and a place holding it are refused");
    write(root / L"Other" / L"note.txt", "mine");
    expect(relocation::refusal(root / L"Other", current, source) == "not_empty",
           "a folder that holds files is refused");
}

void test_room() {
    const long long gigabyte = 1LL << 30;
    expect(relocation::needed(0) == 0 && relocation::needed(2000) == 2100,
           "the reserve is a twentieth of what is copied: links need next to nothing");
    expect(relocation::needed(23 * gigabyte) == 24 * gigabyte, "and at most 1 GB: 23 GB need 24 GB");
    expect(relocation::fits(23 * gigabyte, 34 * gigabyte) && !relocation::fits(23 * gigabyte, 23 * gigabyte) &&
               relocation::fits(23 * gigabyte, 24 * gigabyte) && !relocation::fits(23 * gigabyte, 24 * gigabyte - 1),
           "a copy fits only with its reserve");
    expect(relocation::fits(4096, 5000) && relocation::fits(23 * gigabyte, -1),
           "a linked move fits a nearly full drive; an unknown free space refuses nothing");
}

// A target as a move leaves it when it stops half-way: the launcher's record, files it finished, parts it did not.
fs::path half_made(const fs::path& root, const wchar_t* name) {
    fs::path target = root / name;
    owned::Record record;
    record.source = root / L"Library" / L"Survarium";
    record.files = {"launcher.cfg", "game/resources.00.db"};
    write(target / L"launcher.cfg", "x");
    write(target / L"game" / L"resources.00.db", "archive");
    write((target / L"game" / L"resources.01.db").wstring() + staging::PART, "half an archive");
    write((target / L"game" / L"binaries" / L"x64" / L"survarium.exe").wstring() + staging::PART, "half an exe");
    owned::write(target, record);
    return target;
}

void test_discard(const fs::path& root) {
    fs::path target = half_made(root, L"HalfMade");
    Result discarded = relocation::discard(target);
    std::error_code error;
    expect(discarded.ok && !fs::exists(target, error),
           "a half-built target goes whole: its files, the unfinished parts, the record and the folder");

    fs::path shared = half_made(root, L"WithOthers");
    write(shared / L"my notes.txt", "the player's");
    discarded = relocation::discard(shared);
    expect(discarded.ok && fs::exists(shared / L"my notes.txt", error) && !fs::exists(shared / L"game", error) &&
               !fs::exists(shared / L"launcher.cfg", error) && !fs::exists(shared / owned::RECORD, error),
           "a file of someone else stays, and with it the folder; everything of the launcher is gone");

    fs::path foreign = root / L"NotOurs";
    write(foreign / L"game" / L"resources.00.db", "someone's game");
    write((foreign / L"game" / L"x.db").wstring() + staging::PART, "looks like a part");
    discarded = relocation::discard(foreign);
    expect(discarded.ok && fs::exists(foreign / L"game" / L"resources.00.db", error) &&
               fs::exists((foreign / L"game" / L"x.db").wstring() + staging::PART, error),
           "a folder without the launcher's record is not touched at all");
    expect(relocation::discard(root / L"Nowhere").ok, "a target that was never made is nothing to clean");
}

}  // namespace

int main() {
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path root = fs::path(temp) / (L"resurvarium_relocation_test_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    fs::remove_all(root, error);
    fs::create_directories(root);
    test_places(root);
    test_room();
    test_discard(root);
    fs::remove_all(root, error);
    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
