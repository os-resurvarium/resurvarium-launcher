// The self-install (src/app/self_install.h): never into a relative or missing place, never a copy of a copy, never an
// uninstall of a folder Windows did not give; and the nested folders launchers up to 1.3.0 left when Windows had no
// folder for programs are removed only when every level holds nothing but the launcher. Scratch folders only.
#include <windows.h>
#include <objbase.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "../../src/app/self_install.h"
#include "../../src/core.h"

namespace fs = std::filesystem;

namespace {

int failures = 0;
const wchar_t TEST_KEY[] = L"Software\\ResurvariumTests\\SelfInstall";

void expect(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failures += ok ? 0 : 1;
}

fs::path long_form(const fs::path& path) {
    return L"\\\\?\\" + fs::absolute(path).wstring();
}

void write(const fs::path& path, const std::string& data) {
    fs::create_directories(long_form(path.parent_path()));
    std::ofstream(long_form(path), std::ios::binary | std::ios::trunc) << data;
}

bool present(const fs::path& path) {
    std::error_code error;
    return fs::exists(long_form(path), error);
}

std::string utf16(const char* text) {
    std::string out;
    for (; *text; text++) {
        out += *text;
        out += '\0';
    }
    return out;
}

// What a launcher copy carries in its version resource.
std::string launcher_bytes() {
    return "MZ" + std::string(64, '\0') + utf16("ProductName") + utf16("Resurvarium Launcher") +
           utf16("OriginalFilename") + utf16("ResurvariumLauncher.exe");
}

self_install::Places places_in(const fs::path& root) {
    return self_install::standard([root](self_install::Folder folder) {
        return (root / (folder == self_install::Folder::programs     ? L"Programs"
                        : folder == self_install::Folder::start_menu ? L"StartMenu"
                                                                     : L"Desktop"))
            .wstring();
    });
}

// The real launcher of this build (a shortcut to a made-up exe is refused by Windows).
std::string built_launcher() {
    wchar_t own[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, own, MAX_PATH);
    return core::read_file(fs::path(own).parent_path() / self_install::EXE_NAME);
}

void test_no_place_no_copy(const fs::path& root) {
    fs::path start = root / L"Downloads";
    fs::path exe = start / self_install::EXE_NAME;
    write(exe, built_launcher());
    // Windows without %LOCALAPPDATA%\Programs answered with nothing; 1.3.0 then copied itself into "Resurvarium" below
    // the folder it ran from, again and again
    for (const wchar_t* given : {L"", L"Programs", L"..\\Programs"}) {
        self_install::Places places = self_install::standard([given](self_install::Folder folder) {
            return folder == self_install::Folder::programs ? std::wstring(given) : std::wstring();
        });
        places.uninstall_key = TEST_KEY;
        SetCurrentDirectoryW(start.c_str());
        Result done = self_install::install(places, exe, "1.3.1");
        expect(places.program_folder.empty() && places.start_menu.empty() &&
                   self_install::install_refusal(places, exe, false) == "no_place" && !done.ok &&
                   done.problem == "install_no_place" && !present(start / L"Resurvarium"),
               "no folder or a relative one from Windows (\"" + core::narrow(given) +
                   "\"): no place, no copy, nothing below the start folder");
    }
    self_install::Places places = places_in(root);
    expect(self_install::install_refusal(places, exe, true) == "handed_over",
           "the copy an install started never installs again, whatever the places say");
    self_install::Places below = places;
    below.program_folder = start / L"Resurvarium";
    expect(self_install::install_refusal(below, exe, false) == "below" && !self_install::install(below, exe, "1.3.1").ok,
           "a folder for programs inside the one it runs from is refused");
    places.uninstall_key = TEST_KEY;
    Result installed = self_install::install(places, exe, "1.3.1");
    expect(installed.ok && present(places.program_folder / self_install::EXE_NAME) &&
               present(places.desktop / L"Resurvarium.lnk"),
           "with real places the launcher installs and makes its shortcuts: " + installed.detail);
    // the uninstall of a place Windows did not give empties nothing
    write(start / L"Resurvarium" / L"mine.txt", "the player's");
    self_install::Places nowhere;
    nowhere.uninstall_key = L"Software\\ResurvariumTests\\Nowhere";
    std::vector<fs::path> left;
    self_install::uninstall(nowhere, exe, left);
    expect(present(start / L"Resurvarium" / L"mine.txt") && present(start / self_install::EXE_NAME),
           "an uninstall without an absolute install folder removes no file anywhere");
    SetCurrentDirectoryW(root.c_str());
}

void test_entries_repaired(const fs::path& root) {
    self_install::Places places = places_in(root);
    places.uninstall_key = TEST_KEY;
    fs::path installed = places.program_folder / self_install::EXE_NAME;
    fs::path chain_exe = root / L"Downloads" / L"Resurvarium" / L"Resurvarium" / self_install::EXE_NAME;
    write(chain_exe, launcher_bytes());
    // what the loop left: the entry and a shortcut pointing into the chain
    HKEY key = nullptr;
    RegCreateKeyExW(HKEY_CURRENT_USER, TEST_KEY, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr);
    std::wstring wrong = chain_exe.parent_path().wstring();
    RegSetValueExW(key, L"InstallLocation", 0, REG_SZ, reinterpret_cast<const BYTE*>(wrong.c_str()),
                   static_cast<DWORD>((wrong.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    expect(self_install::repair_entries(places, installed, "1.3.1"), "an entry pointing into a chain is rewritten");
    wchar_t value[MAX_PATH] = {};
    DWORD bytes = sizeof(value);
    RegGetValueW(HKEY_CURRENT_USER, TEST_KEY, L"InstallLocation", RRF_RT_REG_SZ, nullptr, value, &bytes);
    expect(fs::path(value) == places.program_folder, "... to the real install");
    expect(!self_install::repair_entries(places, installed, "1.3.1"), "and then nothing more to rewrite");
}

// root\ResurvariumLauncher.exe and `levels` nested Resurvarium folders, each with a launcher, a shortcut and a part
fs::path make_chain(const fs::path& root, int levels) {
    write(root / self_install::EXE_NAME, launcher_bytes());
    fs::path level = root;
    for (int index = 0; index < levels; index++) {
        level /= L"Resurvarium";
        write(level / self_install::EXE_NAME, launcher_bytes());
        write(level / L"Resurvarium.lnk", "shortcut");
        if (index % 3 == 0) {
            write(level / L"ResurvariumLauncher.exe.resurvarium-new", "part");
        }
    }
    return level;
}

void test_chain_cleanup(const fs::path& base) {
    fs::path running = base / L"Installed" / self_install::EXE_NAME;
    {
        fs::path root = base / L"Chain";
        fs::path deepest = make_chain(root, 18);
        expect(self_install::chain_root(deepest) == root && self_install::chain_root(root) == root,
               "from any level the chain's root is the folder that holds the first launcher");
        std::string note = self_install::remove_chain(root, running);
        expect(note.find("removed 18") == 0 && !present(root / L"Resurvarium") && present(root / self_install::EXE_NAME),
               "an 18-level chain is removed, the start folder and its launcher stay: " + note);
    }
    {
        fs::path root = base / L"Long";
        fs::path deepest = make_chain(root, 26);
        expect(long_form(deepest).wstring().size() > 300, "a chain deeper than 260 characters");
        std::string note = self_install::remove_chain(root, running);
        expect(note.find("removed 26") == 0 && !present(root / L"Resurvarium"), "it is removed too: " + note);
    }
    struct Case {
        const wchar_t* name;
        const char* what;
        void (*spoil)(const fs::path& level);
    };
    const Case cases[] = {
        {L"Foreign", "a level with another file",
         [](const fs::path& level) { write(level / L"notes.txt", "the player's"); }},
        {L"Folder", "a level with another folder",
         [](const fs::path& level) { fs::create_directories(long_form(level / L"Saves")); }},
        {L"NotLauncher", "a level whose exe is no Resurvarium launcher",
         [](const fs::path& level) { write(level / self_install::EXE_NAME, "MZ another program"); }},
    };
    for (const Case& spoiled : cases) {
        fs::path root = base / spoiled.name;
        make_chain(root, 5);
        spoiled.spoil(root / L"Resurvarium" / L"Resurvarium" / L"Resurvarium");
        std::string note = self_install::remove_chain(root, running);
        expect(note.find("stay") != std::string::npos && present(root / L"Resurvarium" / L"Resurvarium" / L"Resurvarium" /
                                                                 L"Resurvarium" / self_install::EXE_NAME),
               std::string(spoiled.what) + ": nothing is removed, the log says why: " + note);
    }
    {
        fs::path root = base / L"Inside";
        fs::path deepest = make_chain(root, 4);
        std::string note = self_install::remove_chain(root, deepest / self_install::EXE_NAME);
        expect(note.find("runs from inside") != std::string::npos && present(deepest),
               "a launcher running from inside the chain leaves it: " + note);
    }
    {
        fs::path root = base / L"Junction";
        make_chain(root, 2);
        fs::path outside = base / L"Elsewhere";
        write(outside / L"keep.txt", "outside");
        fs::path level = root / L"Resurvarium" / L"Resurvarium" / L"Resurvarium";
        std::wstring command = L"cmd /c mklink /J \"" + level.wstring() + L"\" \"" + outside.wstring() + L"\" >nul";
        _wsystem(command.c_str());
        std::string note = self_install::remove_chain(root, running);
        expect(note.find("stay") != std::string::npos && present(outside / L"keep.txt"),
               "a level that is a junction to another place stops it, nothing outside is touched: " + note);
        RemoveDirectoryW(level.c_str());
    }
    expect(self_install::remove_chain(base / L"Installed", running).empty(), "no chain: nothing to say");
}

}  // namespace

int main() {
    if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
        std::printf("FAIL COM did not start\n");
        return 1;
    }
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path root = fs::path(temp) / (L"resurvarium_self_install_test_" + std::to_wstring(GetCurrentProcessId()));
    std::error_code error;
    fs::remove_all(long_form(root), error);
    fs::create_directories(root);
    SetCurrentDirectoryW(root.c_str());
    test_no_place_no_copy(root);
    test_entries_repaired(root);
    test_chain_cleanup(root / L"Chains");
    SetCurrentDirectoryW(temp);
    RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\ResurvariumTests");
    fs::remove_all(long_form(root), error);
    CoUninitialize();
    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
