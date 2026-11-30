// The runtime's crash diagnostics (runtime/core/diagnostics.h) in this process: a DXGI wrapper beside survarium.exe is
// named and flagged, the game's own DLLs and Windows' are left out, and the game folder's other files are listed.
//   diagnostics_test <dxgi stub dll> [another DLL to load and show, e.g. a DXVK d3d11.dll]
#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "../../runtime/core/diagnostics.h"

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

}  // namespace

int wmain(int count, wchar_t** arguments) {
    if (count < 2) {
        std::printf("diagnostics_test <dxgi stub dll> [DLL]\n");
        return 2;
    }
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path root = fs::path(temp) / (L"resurvarium_diagnostics_test_" + std::to_wstring(GetCurrentProcessId()));
    fs::path binaries = root / L"Survarium" / L"game" / L"binaries" / L"x64";
    std::error_code error;
    fs::create_directories(binaries);
    // first a real DLL to show, when given (before the stand-in dxgi.dll is there: a DXVK d3d11.dll then binds to
    // Windows' dxgi.dll, as on the player's PC)
    HMODULE extra = nullptr;
    if (count > 2) {
        fs::copy_file(arguments[2], binaries / fs::path(arguments[2]).filename(), fs::copy_options::overwrite_existing,
                      error);
        extra = LoadLibraryExW((binaries / fs::path(arguments[2]).filename()).c_str(), nullptr,
                               LOAD_WITH_ALTERED_SEARCH_PATH);
    }
    // the wrapper as a player had it beside the exe, and the game's own DLL name for comparison
    fs::copy_file(arguments[1], binaries / L"dxgi.dll", fs::copy_options::overwrite_existing, error);
    fs::copy_file(arguments[1], binaries / L"bugtrap.dll", fs::copy_options::overwrite_existing, error);
    fs::create_directories(binaries / L"BattlEye");
    fs::copy_file(arguments[1], binaries / L"BattlEye" / L"BEClient_x64.dll", fs::copy_options::overwrite_existing, error);
    write(binaries / L"survarium.exe", "the game");
    write(binaries / L"survarium_d3d11.log", "DXVK's log");
    write(root / L"Survarium" / L"launcher.cfg", "language 1");
    write(root / L"Survarium" / L"resurvarium_install.txt", "# Resurvarium");
    HMODULE wrapper = LoadLibraryExW((binaries / L"dxgi.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    HMODULE own = LoadLibraryExW((binaries / L"bugtrap.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    HMODULE battleye = LoadLibraryExW((binaries / L"BattlEye" / L"BEClient_x64.dll").c_str(), nullptr,
                                      LOAD_WITH_ALTERED_SEARCH_PATH);
    std::wstring game = (root / L"Survarium" / L"game").wstring();
    std::vector<std::string> lines = runtime::diagnostics::foreign_modules(game);
    std::string files = runtime::diagnostics::foreign_files(game);
    for (const std::string& line : lines) {
        std::printf("     | %s\n", line.c_str());
    }
    std::printf("     | %s\n", files.c_str());
    std::string all;
    for (const std::string& line : lines) {
        all += line + "\n";
    }
    expect(wrapper && all.find("dxgi.dll") != std::string::npos &&
               all.find("exports CreateDXGIFactory") != std::string::npos &&
               all.find("takes the name of a Windows DLL") != std::string::npos,
           "a dxgi.dll beside the exe is named and flagged as standing before Direct3D");
    expect(own && all.find("bugtrap.dll") == std::string::npos && all.find("\\Windows\\") == std::string::npos &&
               all.find("\\WINDOWS\\") == std::string::npos,
           "the game's own DLLs and Windows' are left out");
    expect(battleye && all.find("BEClient_x64.dll") == std::string::npos && files.find("BEClient") == std::string::npos,
           "the game's own DLL in a subfolder (BattlEye's) is left out");
    expect(files.find("game/binaries/x64/dxgi.dll") != std::string::npos &&
               files.find("game/binaries/x64/survarium_d3d11.log") != std::string::npos &&
               files.find("launcher.cfg") == std::string::npos && files.find("resurvarium_install") == std::string::npos &&
               files.find("survarium.exe") == std::string::npos,
           "the game folder's files that are not the game's are listed, the game's and the launcher's are not");
    if (battleye) {
        FreeLibrary(battleye);
    }
    if (extra) {
        FreeLibrary(extra);
    }
    FreeLibrary(own);
    FreeLibrary(wrapper);
    fs::remove_all(root, error);
    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
