#include "diagnostics.h"

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <cwctype>
#include <filesystem>
#include <set>

#include "../../src/app/known_files.h"
#include "../../src/app/layout.h"
#include "log.h"
#include "text.h"

namespace fs = std::filesystem;

namespace runtime::diagnostics {
namespace {

std::wstring remembered_folder;

std::wstring lowered(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), ::towlower);
    return value;
}

std::string lowered(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char letter) {
        return static_cast<char>(std::tolower(letter));
    });
    return value;
}

bool starts_with(const std::wstring& text, const std::wstring& start) {
    return text.size() >= start.size() && text.compare(0, start.size(), start) == 0;
}

std::wstring windows_folder() {
    wchar_t folder[MAX_PATH] = {};
    if (!GetWindowsDirectoryW(folder, MAX_PATH)) {
        return L"c:\\windows\\";
    }
    return lowered(std::wstring(folder)) + L"\\";
}

// The game's own files (BattlEye's subfolder too) and the launcher's original DLL, by lower-case path below the
// Survarium folder with backslashes.
const std::set<std::wstring>& own_files() {
    static const std::set<std::wstring> paths = [] {
        std::set<std::wstring> found;
        for (const known_files::File& file : known_files::FILES) {
            std::wstring path = text::widen(lowered(std::string(file.path)).c_str(), CP_UTF8);
            std::replace(path.begin(), path.end(), L'/', L'\\');
            found.insert(path);
        }
        found.insert(L"game\\binaries\\x64\\vostok_scaleform_orig.dll");
        return found;
    }();
    return paths;
}

// A string of the module's version resource ("CompanyName"), through version.dll from System32, loaded only now.
std::string version_text(const std::wstring& path, const wchar_t* key, std::string& version) {
    static HMODULE library = LoadLibraryExW(L"version.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    using SizeOf = DWORD(WINAPI*)(LPCWSTR, LPDWORD);
    using InfoOf = BOOL(WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
    using Query = BOOL(WINAPI*)(LPCVOID, LPCWSTR, LPVOID*, PUINT);
    auto size_of = library ? (SizeOf)GetProcAddress(library, "GetFileVersionInfoSizeW") : nullptr;
    auto info_of = library ? (InfoOf)GetProcAddress(library, "GetFileVersionInfoW") : nullptr;
    auto query = library ? (Query)GetProcAddress(library, "VerQueryValueW") : nullptr;
    DWORD ignored = 0;
    DWORD size = size_of && info_of && query ? size_of(path.c_str(), &ignored) : 0;
    if (!size) {
        return "";
    }
    std::vector<unsigned char> data(size);
    if (!info_of(path.c_str(), 0, size, data.data())) {
        return "";
    }
    VS_FIXEDFILEINFO* fixed = nullptr;
    UINT length = 0;
    if (query(data.data(), L"\\", reinterpret_cast<void**>(&fixed), &length) && fixed) {
        version = std::to_string(HIWORD(fixed->dwFileVersionMS)) + "." + std::to_string(LOWORD(fixed->dwFileVersionMS)) +
                  "." + std::to_string(HIWORD(fixed->dwFileVersionLS)) + "." + std::to_string(LOWORD(fixed->dwFileVersionLS));
    }
    struct Translation {
        WORD language;
        WORD code_page;
    }* translations = nullptr;
    if (!query(data.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&translations), &length) ||
        length < sizeof(Translation)) {
        return "";
    }
    wchar_t name[96] = {};
    swprintf_s(name, L"\\StringFileInfo\\%04x%04x\\%s", translations[0].language, translations[0].code_page, key);
    wchar_t* value = nullptr;
    if (!query(data.data(), name, reinterpret_cast<void**>(&value), &length) || !value) {
        return "";
    }
    return text::narrow(value);
}

// Why a module may stand between the game and Direct3D, or empty.
std::string interception(HMODULE module, const std::wstring& name) {
    std::string why;
    for (const char* entry : {"CreateDXGIFactory", "CreateDXGIFactory1", "CreateDXGIFactory2", "D3D11CreateDevice",
                              "Direct3DCreate9"}) {
        if (GetProcAddress(module, entry)) {
            why += std::string(why.empty() ? "" : ", ") + "exports " + entry;
        }
    }
    for (const wchar_t* windows : {L"dxgi.dll", L"d3d11.dll", L"d3d10core.dll", L"d3d9.dll", L"d3d8.dll",
                                   L"dinput8.dll", L"version.dll", L"winmm.dll", L"opengl32.dll"}) {
        if (name == windows) {
            why += std::string(why.empty() ? "" : ", ") + "takes the name of a Windows DLL";
        }
    }
    for (const wchar_t* known : {L"reshade", L"dxvk", L"rtss", L"rivatuner", L"overlay", L"specialk", L"enb"}) {
        if (name.find(known) != std::wstring::npos) {
            why += std::string(why.empty() ? "" : ", ") + "a known wrapper's or overlay's name";
            break;
        }
    }
    return why;
}

bool launcher_own(const std::string& relative) {
    for (const char* file : layout::LAUNCHER_FILES) {
        if (relative == file) {
            return true;
        }
    }
    for (const char* ending : layout::LAUNCHER_ENDINGS) {
        std::string tail = ending;
        if (relative.size() > tail.size() && relative.compare(relative.size() - tail.size(), tail.size(), tail) == 0) {
            return true;
        }
    }
    return false;
}

}  // namespace

void remember(const std::wstring& game_folder) {
    remembered_folder = game_folder;
}

std::vector<std::string> foreign_modules(const std::wstring& game_folder) {
    HMODULE modules[1024] = {};
    DWORD bytes = 0;
    K32EnumProcessModules(GetCurrentProcess(), modules, sizeof(modules), &bytes);
    std::wstring windows = windows_folder();
    std::wstring survarium = lowered(fs::path(game_folder).parent_path().wstring()) + L"\\";
    std::vector<std::string> lines;
    int interceptors = 0;
    for (DWORD index = 0; index < bytes / sizeof(HMODULE) && index < 1024; index++) {
        wchar_t path[MAX_PATH * 2] = {};
        GetModuleFileNameW(modules[index], path, MAX_PATH * 2);
        std::wstring lower = lowered(std::wstring(path));
        std::wstring name = lowered(fs::path(lower).filename().wstring());
        bool own = starts_with(lower, survarium) && own_files().count(lower.substr(survarium.size()));
        if (lower.empty() || starts_with(lower, windows) || own) {
            continue;
        }
        std::string version;
        std::string company = version_text(path, L"CompanyName", version);
        std::string product = version_text(path, L"ProductName", version);
        std::string why = interception(modules[index], name);
        interceptors += why.empty() ? 0 : 1;
        lines.push_back("  " + text::narrow(path) + " (version " + (version.empty() ? "none" : version) +
                        (company.empty() ? "" : ", " + company) + (product.empty() ? "" : ", " + product) + ")" +
                        (why.empty() ? "" : "  <- may stand between the game and Direct3D: " + why));
    }
    lines.insert(lines.begin(), std::to_string(lines.size()) + " module(s) neither Windows' nor the game's, " +
                                    std::to_string(interceptors) + " of them before Direct3D" +
                                    (lines.empty() ? "" : ":"));
    return lines;
}

std::string foreign_files(const std::wstring& game_folder) {
    std::set<std::string> known;
    for (const known_files::File& file : known_files::FILES) {
        known.insert(lowered(std::string(file.path)));
    }
    std::vector<std::string> found;
    std::error_code error;
    fs::path root = fs::path(game_folder).parent_path();  // the launcher's folder: game_folder is its "game"
    for (auto item = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, error);
         !error && item != fs::end(item); item.increment(error)) {
        if (!item->is_regular_file(error)) {
            continue;
        }
        std::string relative = lowered(text::narrow(fs::relative(item->path(), root, error).wstring()));
        std::replace(relative.begin(), relative.end(), '\\', '/');
        if (!known.count(relative) && !launcher_own(relative) && relative != "game/binaries/x64/runtime.cfg") {
            found.push_back(relative);
        }
    }
    std::string shown;
    for (size_t index = 0; index < found.size() && index < 8; index++) {
        shown += (shown.empty() ? "" : ", ") + found[index];
    }
    return std::to_string(found.size()) + " file(s) in the game folder that are not the game's" +
           (found.empty() ? "" : ": " + shown + (found.size() > 8 ? ", ..." : ""));
}

void report(const char* moment) {
    if (remembered_folder.empty()) {
        return;
    }
    log::line("diagnostics (%s): %s", moment, foreign_files(remembered_folder).c_str());
    for (const std::string& line : foreign_modules(remembered_folder)) {
        log::line("diagnostics (%s): %s", moment, line.c_str());
    }
}

}  // namespace runtime::diagnostics
