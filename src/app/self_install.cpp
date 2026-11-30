#include "self_install.h"

#include <windows.h>
#include <objbase.h>
#include <shlobj.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cwctype>
#include <thread>

#include "../core.h"
#include "disk.h"
#include "endpoints.h"
#include "layout.h"
#include "relocation.h"
#include "release.h"

namespace fs = std::filesystem;

namespace self_install {

namespace {

constexpr wchar_t SHORTCUT_NAME[] = L"Resurvarium.lnk";
constexpr wchar_t CHAIN_LEVEL[] = L"Resurvarium";

std::string file_version(const fs::path& exe) {
    DWORD ignored = 0;
    DWORD size = GetFileVersionInfoSizeW(exe.c_str(), &ignored);
    if (!size) {
        return "";
    }
    std::vector<unsigned char> data(size);
    VS_FIXEDFILEINFO* info = nullptr;
    UINT length = 0;
    if (!GetFileVersionInfoW(exe.c_str(), 0, size, data.data()) ||
        !VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &length) || !info) {
        return "";
    }
    return std::to_string(HIWORD(info->dwFileVersionMS)) + "." + std::to_string(LOWORD(info->dwFileVersionMS)) + "." +
           std::to_string(HIWORD(info->dwFileVersionLS));
}

Result make_shortcut(const fs::path& link, const fs::path& exe) {
    std::error_code error;
    fs::create_directories(link.parent_path(), error);
    IShellLinkW* shell_link = nullptr;
    HRESULT done = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell_link));
    if (FAILED(done)) {
        return Result::failure("install", "cannot make shortcuts (COM error " + std::to_string(done) + ")");
    }
    shell_link->SetPath(exe.c_str());
    shell_link->SetWorkingDirectory(exe.parent_path().c_str());
    shell_link->SetDescription(L"Resurvarium Launcher");
    shell_link->SetIconLocation(exe.c_str(), 0);
    IPersistFile* file = nullptr;
    done = shell_link->QueryInterface(IID_PPV_ARGS(&file));
    if (SUCCEEDED(done)) {
        done = file->Save(link.c_str(), TRUE);
        file->Release();
    }
    shell_link->Release();
    if (FAILED(done)) {
        char code[16] = {};
        snprintf(code, sizeof(code), "%08lx", static_cast<unsigned long>(done));
        return Result::failure("install", "cannot save the shortcut " + core::narrow(link.wstring()) + " (" + code + ")");
    }
    return Result::success();
}

// The program a shortcut starts, or empty.
fs::path shortcut_target(const fs::path& link) {
    IShellLinkW* shell_link = nullptr;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell_link)))) {
        return {};
    }
    fs::path target;
    IPersistFile* file = nullptr;
    if (SUCCEEDED(shell_link->QueryInterface(IID_PPV_ARGS(&file)))) {
        wchar_t path[MAX_PATH * 4] = {};
        if (SUCCEEDED(file->Load(link.c_str(), STGM_READ)) &&
            SUCCEEDED(shell_link->GetPath(path, MAX_PATH * 4, nullptr, SLGP_RAWPATH))) {
            target = path;
        }
        file->Release();
    }
    shell_link->Release();
    return target;
}

// Both shortcuts, each only where Windows gave a folder.
Result make_shortcuts(const Places& places, const fs::path& exe) {
    for (const fs::path& folder : {places.start_menu, places.desktop}) {
        if (usable(folder)) {
            Result made = make_shortcut(folder / SHORTCUT_NAME, exe);
            if (!made.ok) {
                return made;
            }
        }
    }
    return Result::success();
}

bool set_string(HKEY key, const wchar_t* name, const std::wstring& value) {
    auto bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
    return RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes) == ERROR_SUCCESS;
}

bool set_number(HKEY key, const wchar_t* name, DWORD value) {
    return RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value)) ==
           ERROR_SUCCESS;
}

std::wstring entry_location(const Places& places) {
    wchar_t value[MAX_PATH * 4] = {};
    DWORD bytes = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, places.uninstall_key.c_str(), L"InstallLocation", RRF_RT_REG_SZ, nullptr,
                     value, &bytes) != ERROR_SUCCESS) {
        return L"";
    }
    return value;
}

Result write_uninstall_entry(const Places& places, const fs::path& exe, const std::string& version) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, places.uninstall_key.c_str(), 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS) {
        return Result::failure("install", "cannot write the uninstall entry");
    }
    std::wstring quoted = L"\"" + exe.wstring() + L"\"";
    bool written = set_string(key, L"DisplayName", L"Resurvarium Launcher") &&
                   set_string(key, L"DisplayVersion", core::widen(version)) &&
                   set_string(key, L"Publisher", L"Resurvarium (community project)") &&
                   set_string(key, L"DisplayIcon", exe.wstring() + L",0") &&
                   set_string(key, L"InstallLocation", exe.parent_path().wstring()) &&
                   set_string(key, L"UninstallString", quoted + L" --uninstall") &&
                   (DEFAULT_SITE[0] == '\0' || set_string(key, L"URLInfoAbout", L"https://" + core::widen(DEFAULT_SITE))) &&
                   set_number(key, L"EstimatedSize", static_cast<DWORD>(core::read_file(exe).size() / 1024)) &&
                   set_number(key, L"NoModify", 1) && set_number(key, L"NoRepair", 1);
    RegCloseKey(key);
    return written ? Result::success() : Result::failure("install", "cannot write the uninstall entry's values");
}

// ---- the chains an older launcher's install loop left

// The same path in the form Win32 takes at any length (the launcher's manifest is not long-path aware).
fs::path long_form(const fs::path& path) {
    std::wstring text = fs::absolute(path).wstring();
    if (text.rfind(L"\\\\?\\", 0) == 0) {
        return text;
    }
    return text.rfind(L"\\\\", 0) == 0 ? L"\\\\?\\UNC\\" + text.substr(2) : L"\\\\?\\" + text;
}

bool same_name(const std::wstring& left, const std::wstring& right) {
    return _wcsicmp(left.c_str(), right.c_str()) == 0;
}

bool reparse_point(const fs::path& path) {
    DWORD attributes = GetFileAttributesW(long_form(path).c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT);
}

// A Resurvarium launcher by its version resource: its product name and its original file name.
bool is_launcher(const fs::path& file) {
    std::string bytes = core::read_file(long_form(file));
    auto utf16 = [](const char* text) {
        std::string out;
        for (; *text; text++) {
            out += *text;
            out += '\0';
        }
        return out;
    };
    return bytes.size() > 2 && bytes.compare(0, 2, "MZ") == 0 &&
           bytes.find(utf16("Resurvarium Launcher")) != std::string::npos &&
           bytes.find(utf16("ResurvariumLauncher.exe")) != std::string::npos;
}

// A launcher part file left by a copy: ResurvariumLauncher.exe.resurvarium-new and the like.
bool launcher_part(const std::wstring& name) {
    if (name.size() <= wcslen(EXE_NAME) || _wcsnicmp(name.c_str(), EXE_NAME, wcslen(EXE_NAME)) != 0) {
        return false;
    }
    std::wstring ending = name.substr(wcslen(EXE_NAME));
    for (const char* known : layout::LAUNCHER_ENDINGS) {
        if (same_name(ending, core::widen(known))) {
            return true;
        }
    }
    return false;
}

// Why `folder` is not a chain level (holding the launcher, maybe its shortcut and part files, and at most the next
// level), or empty.
std::wstring not_a_level(const fs::path& folder, bool next_level_allowed) {
    if (reparse_point(folder)) {
        return L"it is a link to another place";
    }
    std::error_code error;
    for (auto item = fs::directory_iterator(long_form(folder), error); !error && item != fs::end(item);
         item.increment(error)) {
        std::wstring name = item->path().filename().wstring();
        bool directory = item->is_directory(error);
        if (directory && next_level_allowed && same_name(name, CHAIN_LEVEL) && !reparse_point(item->path())) {
            continue;
        }
        bool own = !directory && ((same_name(name, EXE_NAME) && is_launcher(item->path())) ||
                                  same_name(name, SHORTCUT_NAME) || launcher_part(name));
        if (!own) {
            return L"it holds " + name;
        }
    }
    return error ? L"it cannot be read" : L"";
}

}  // namespace

std::wstring known_folder(Folder folder) {
    const KNOWNFOLDERID& id = folder == Folder::programs     ? FOLDERID_UserProgramFiles
                              : folder == Folder::start_menu ? FOLDERID_Programs
                                                             : FOLDERID_Desktop;
    PWSTR path = nullptr;
    std::wstring out;
    // KF_FLAG_CREATE: the folder for programs (%LOCALAPPDATA%\Programs) is missing on many PCs, and without the flag
    // Windows then answers with an error instead of the path
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_CREATE, nullptr, &path))) {
        out = path;
    }
    CoTaskMemFree(path);
    return out;
}

bool usable(const fs::path& place) {
    return !place.empty() && place.is_absolute();
}

Places standard(const std::function<std::wstring(Folder)>& lookup) {
    auto place = [&](Folder folder) {
        fs::path found = lookup(folder);
        return usable(found) ? found : fs::path();
    };
    Places places;
    fs::path programs = place(Folder::programs);
    places.program_folder = programs.empty() ? fs::path() : programs / L"Resurvarium";
    places.start_menu = place(Folder::start_menu);
    places.desktop = place(Folder::desktop);
    places.uninstall_key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Resurvarium";
    return places;
}

fs::path installed_exe(const Places& places) {
    return usable(places.program_folder) ? places.program_folder / EXE_NAME : fs::path();
}

bool is_installed(const Places& places, const fs::path& own_exe) {
    std::error_code error;
    return usable(places.program_folder) && fs::equivalent(installed_exe(places), own_exe, error);
}

std::string install_refusal(const Places& places, const fs::path& own_exe, bool handed_over) {
    if (handed_over) {
        return "handed_over";
    }
    if (!usable(places.program_folder)) {
        return "no_place";
    }
    return relocation::within(places.program_folder, own_exe.parent_path()) ? "below" : "";
}

Result install(const Places& places, const fs::path& own_exe, const std::string& version) {
    std::string refusal = install_refusal(places, own_exe, false);
    if (!refusal.empty()) {
        return Result::failure("install_" + refusal, refusal == "no_place"
                                                         ? "Windows gave no folder for programs"
                                                         : "the folder for programs lies inside the one it runs from");
    }
    fs::path target = installed_exe(places);
    std::string installed = file_version(target);
    // an old download never replaces a newer installed launcher
    bool keep_installed = !installed.empty() && release::older(version, installed);
    if (!keep_installed && !is_installed(places, own_exe)) {
        std::string bytes = core::read_file(own_exe);
        if (bytes.empty()) {
            return Result::failure("install", "cannot read " + core::narrow(own_exe.wstring()));
        }
        Result copied = disk::write_whole(target, bytes);
        if (!copied.ok) {
            return copied;
        }
    }
    Result shortcuts = make_shortcuts(places, target);
    if (!shortcuts.ok) {
        return shortcuts;
    }
    return write_uninstall_entry(places, target, keep_installed ? installed : version);
}

bool repair_entries(const Places& places, const fs::path& own_exe, const std::string& version) {
    if (!is_installed(places, own_exe)) {
        return false;
    }
    std::error_code error;
    bool stale = !fs::equivalent(fs::path(entry_location(places)), places.program_folder, error);
    for (const fs::path& folder : {places.start_menu, places.desktop}) {
        fs::path link = folder / SHORTCUT_NAME;
        if (usable(folder) && fs::exists(link, error)) {
            stale = stale || !fs::equivalent(shortcut_target(link), own_exe, error);
        }
    }
    if (!stale) {
        return false;
    }
    std::string installed = file_version(own_exe);
    return make_shortcuts(places, own_exe).ok &&
           write_uninstall_entry(places, own_exe, installed.empty() ? version : installed).ok;
}

Result uninstall(const Places& places, const fs::path& own_exe, std::vector<fs::path>& left) {
    LSTATUS gone = RegDeleteTreeW(HKEY_CURRENT_USER, places.uninstall_key.c_str());
    bool entry_gone = gone == ERROR_SUCCESS || gone == ERROR_FILE_NOT_FOUND;
    for (const fs::path& folder : {places.start_menu, places.desktop}) {
        if (usable(folder)) {
            disk::remove(folder / SHORTCUT_NAME);
        }
    }
    // only an absolute folder that holds the launcher: a place Windows did not give is never emptied
    std::error_code error;
    if (usable(places.program_folder) && fs::is_regular_file(installed_exe(places), error)) {
        for (const auto& item : fs::directory_iterator(places.program_folder, error)) {
            if (fs::equivalent(item.path(), own_exe, error) || !disk::remove(item.path())) {
                left.push_back(item.path());
            }
        }
        if (left.empty()) {
            RemoveDirectoryW(places.program_folder.c_str());
        }
    }
    return entry_gone ? Result::success() : Result::failure("install", "cannot remove the uninstall entry");
}

void remove_after_exit(const fs::path& exe) {
    wchar_t folder[MAX_PATH] = {};
    GetSystemDirectoryW(folder, MAX_PATH);
    fs::path cmd = fs::path(folder) / L"cmd.exe";
    // ping waits two seconds without a console of its own (timeout.exe needs one)
    std::wstring command = L"\"" + cmd.wstring() + L"\" /d /c ping -n 3 127.0.0.1 >nul & del /f /q \"" +
                           exe.wstring() + L"\" & rmdir \"" + exe.parent_path().wstring() + L"\"";
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (CreateProcessW(cmd.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder,
                       &startup, &process)) {
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
    }
}

fs::path chain_root(const fs::path& start_folder) {
    fs::path root = start_folder;
    // up while this folder is a level whose parent holds the launcher that made it
    while (root.has_parent_path() && root.parent_path() != root && same_name(root.filename().wstring(), CHAIN_LEVEL) &&
           not_a_level(root, true).empty() && is_launcher(root.parent_path() / EXE_NAME)) {
        root = root.parent_path();
    }
    return root;
}

std::string remove_chain(const fs::path& root, const fs::path& running_exe) {
    std::vector<fs::path> levels;
    std::error_code error;
    for (fs::path level = root / CHAIN_LEVEL; fs::is_directory(long_form(level), error); level /= CHAIN_LEVEL) {
        levels.push_back(level);
    }
    if (levels.empty()) {
        return "";
    }
    std::string where = core::narrow(levels.front().wstring());
    for (size_t index = 0; index < levels.size(); index++) {
        std::wstring why = not_a_level(levels[index], index + 1 < levels.size());
        if (!why.empty()) {
            return "the nested folders an older launcher's install left below " + core::narrow(root.wstring()) +
                   " stay: level " + std::to_string(index + 1) + " is not one of them (" + core::narrow(why) + ")";
        }
    }
    if (relocation::within(running_exe, levels.front())) {
        return "the nested folders " + where + " stay: the launcher runs from inside them";
    }
    for (auto level = levels.rbegin(); level != levels.rend(); ++level) {
        for (auto item = fs::directory_iterator(long_form(*level), error); !error && item != fs::end(item);
             item.increment(error)) {
            if (item->is_directory(error)) {
                continue;
            }
            // the launcher that made the next level may still be ending: a few tries
            for (int attempt = 0; attempt < 30 && !disk::remove(item->path()); attempt++) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
        if (!RemoveDirectoryW(long_form(*level).c_str())) {
            return "the nested folders " + where + " were only partly removed: " +
                   disk::windows_error(GetLastError()) + " at level " +
                   std::to_string(levels.rend() - level);
        }
    }
    return "removed " + std::to_string(levels.size()) + " nested folders an older launcher's install left: " + where;
}

}  // namespace self_install
