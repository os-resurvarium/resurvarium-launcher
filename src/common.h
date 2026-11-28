// Shared by the launcher, the starter and the runtime.
#pragma once
#include <cstdint>

// The only client build the patches are made for: Steam 0.69d.
constexpr const char* KNOWN_EXE_SHA256 = "1e1ae04dc981fc4f5734c56559fb0f2e0e74c787bcc53ebbfdc233f440d65448";
constexpr uint64_t IMAGE_BASE = 0x200000000ull;  // the exe has no relocations
// Its PE headers, which the runtime checks in memory before it reads or changes the game's code.
constexpr uint32_t KNOWN_EXE_TIMESTAMP = 0x621380d9;   // linked 2022-02-21
constexpr uint32_t KNOWN_EXE_IMAGE_SIZE = 0x15e38000;
// The proxy forwards to exactly this DLL.
constexpr const char* KNOWN_SCALEFORM_SHA256 = "087b07af5e8265da612e5c8d4ba079fd2833e1f2963f1fd38e447b6b99db6681";

// The proxy then reads runtime_selftest.cfg and ends the process before the game's code runs.
constexpr const wchar_t* SELF_TEST_OPTION = L"-resurvarium_selftest";

// The game mounts game\resources.NN.db in name order, later ones win; the shipped ones are 00..75.
constexpr int FIRST_MOD_SLOT = 76;
constexpr int LAST_MOD_SLOT = 99;  // two digits keep the name order equal to the number order

// The starter's settings for the hook DLL.
constexpr const wchar_t* ENV_GAME_DIR = L"RESURV_GAME_DIR";
constexpr const wchar_t* ENV_MOUNTS = L"RESURV_MOUNTS";
constexpr const wchar_t* ENV_TEXTS = L"RESURV_TEXTS";
constexpr const wchar_t* ENV_LOG = L"RESURV_LOG";
constexpr const wchar_t* ENV_SELFTEST = L"RESURV_SELFTEST";

// Exit codes of a self-test run.
constexpr unsigned SELFTEST_PASSED = 0x5E1F;
constexpr unsigned SELFTEST_FAILED = 0x5E1E;
