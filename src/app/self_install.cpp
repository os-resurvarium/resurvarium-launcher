#include "self_install.h"

#include <windows.h>
#include <objbase.h>
#include <shlobj.h>

#include "../core.h"
#include "disk.h"
#include "endpoints.h"
#include "release.h"

namespace fs = std::filesystem;

namespace self_install {

namespace {

constexpr wchar_t SHORTCUT_NAME[] = L"Resurvarium.lnk";

std::wstring known_folder(REFKNOWNFOLDERID id) {
    PWSTR path = nullptr;
    std::wstring out;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &path))) {
        out = path;
    }
    CoTaskMemFree(path);
    return out;
}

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
        return Result::failure("install", "cannot save the shortcut " + core::narrow(link.wstring()));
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

}  // namespace

Places standard() {
    Places places;
    places.program_folder = fs::path(known_folder(FOLDERID_UserProgramFiles)) / L"Resurvarium";
    places.start_menu = known_folder(FOLDERID_Programs);
    places.desktop = known_folder(FOLDERID_Desktop);
    places.uninstall_key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\Resurvarium";
    return places;
}

fs::path installed_exe(const Places& places) {
    return places.program_folder / EXE_NAME;
}

bool is_installed(const Places& places, const fs::path& own_exe) {
    std::error_code error;
    return fs::equivalent(installed_exe(places), own_exe, error);
}

Result install(const Places& places, const fs::path& own_exe, const std::string& version) {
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
    Result shortcut = make_shortcut(places.start_menu / SHORTCUT_NAME, target);
    if (shortcut.ok) {
        shortcut = make_shortcut(places.desktop / SHORTCUT_NAME, target);
    }
    if (!shortcut.ok) {
        return shortcut;
    }
    return write_uninstall_entry(places, target, keep_installed ? installed : version);
}

Result uninstall(const Places& places, const fs::path& own_exe, std::vector<fs::path>& left) {
    LSTATUS gone = RegDeleteTreeW(HKEY_CURRENT_USER, places.uninstall_key.c_str());
    bool entry_gone = gone == ERROR_SUCCESS || gone == ERROR_FILE_NOT_FOUND;
    disk::remove(places.start_menu / SHORTCUT_NAME);
    disk::remove(places.desktop / SHORTCUT_NAME);
    std::error_code error;
    for (const auto& item : fs::directory_iterator(places.program_folder, error)) {
        if (fs::equivalent(item.path(), own_exe, error) || !disk::remove(item.path())) {
            left.push_back(item.path());
        }
    }
    if (left.empty()) {
        RemoveDirectoryW(places.program_folder.c_str());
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

}  // namespace self_install
