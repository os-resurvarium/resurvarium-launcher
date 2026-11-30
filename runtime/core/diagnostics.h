// What a crash in the game's renderer needs to explain itself: the modules in the game process that are neither
// Windows' nor the game's own (a DXVK d3d11.dll beside survarium.exe, an overlay), and the files in the launcher's game
// folder that are not the game's. Read only; names, paths and version strings, never addresses or account data.
#pragma once
#include <string>
#include <vector>

namespace runtime::diagnostics {

// The game folder the reports compare with: Settings::game_folder, the "game" folder inside the launcher's folder.
void remember(const std::wstring& game_folder);

// One line per module loaded in this process that is not Windows' (under the Windows folder) or one of the game's
// own files in its binaries folder: name, path, version, company and product, and why it may stand between the game
// and Direct3D (it exports CreateDXGIFactory or D3D11CreateDevice, it takes a Windows graphics DLL's name, or its
// name is a known wrapper's or overlay's). A first line counts them.
std::vector<std::string> foreign_modules(const std::wstring& game_folder);

// One line: the files of the game folder that are neither the game's (known_files.h) nor the launcher's own.
std::string foreign_files(const std::wstring& game_folder);

// Both, into hook.log, once per moment ("the game window appeared", "the lobby opened").
void report(const char* moment);

}  // namespace runtime::diagnostics
