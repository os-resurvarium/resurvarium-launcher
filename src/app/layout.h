// What may be in the launcher's own game folder: the game's files (exactly those of known_files.h) and the launcher's
// own files, defined here. owned.cpp classifies by these lists and tools/release.py reads them from this file, so each
// stays a plain list (string literals or the names of the constants above it, no comments inside).
#pragma once

namespace layout {

// Where a clean install keeps the game's files (release.py looks there for `files`): these at the top,
// game/resources.NN.db up to the last shipped archive, and what lies under game/<folder>/.
constexpr const char* GAME_TOP_FILES[] = {"launcher.cfg", "survarium_install_script.vdf", "uninstall.sus"};
constexpr const char* GAME_FOLDERS[] = {"binaries", "launcher", "resources"};
constexpr int LAST_ARCHIVE = 75;  // resources.76.db and up are the runtime's package slots: mounted, never files

// The launcher's own files, each written only by the launcher. The proxy takes the game DLL's name: in a source
// folder that name is the game's file, in the launcher's folder it is the launcher's.
constexpr char PROXY[] = "game/binaries/x64/vostok_scaleform.dll";
constexpr char ORIGINAL[] = "game/binaries/x64/vostok_scaleform_orig.dll";  // the game's DLL the proxy forwards to
constexpr char CONFIG[] = "game/binaries/x64/runtime.cfg";
constexpr char TEST_CONFIG[] = "game/binaries/x64/runtime_selftest.cfg";
constexpr char RECORD[] = "resurvarium_install.txt";
constexpr char LOCK[] = "resurvarium_lock.txt";
constexpr char JOURNAL[] = "resurvarium_swap.txt";
constexpr const char* LAUNCHER_FILES[] = {PROXY, ORIGINAL, CONFIG, TEST_CONFIG, RECORD, LOCK, JOURNAL};

// Any file with these endings is the launcher's too: a file waiting for the swap, the old one during it, a file
// being written (disk::write_whole) or copied (disk::place).
constexpr char PART[] = ".resurvarium-part";
constexpr char OLD[] = ".resurvarium-old";
constexpr char NEW[] = ".resurvarium-new";
constexpr char COPY[] = ".resurvarium-copy";
constexpr const char* LAUNCHER_ENDINGS[] = {PART, OLD, NEW, COPY};

}  // namespace layout
