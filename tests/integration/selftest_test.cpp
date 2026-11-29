// The runtime's self-test in a real 0.69d client, through the proxy and the starter, without a window.
// Needs RESURVARIUM_GAME_COPY = a Survarium folder (only read); skipped without it.
#include <windows.h>

#include <cstdio>
#include <fstream>

#include "../../src/app/runtime_files.h"
#include "../../src/app/update.h"
#include "../../src/common.h"
#include "../../src/core.h"

namespace fs = std::filesystem;

namespace {

int failures = 0;
constexpr int SKIPPED = 77;  // ctest's SKIP_RETURN_CODE (CMakeLists.txt): a skip is reported as one, not as passed

void expect(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failures += ok ? 0 : 1;
}

void quiet(const char*, long long, long long) {}

int run(const std::wstring& command, const fs::path& folder) {
    std::wstring line = command;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(nullptr, line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, folder.c_str(),
                        &startup, &process)) {
        return -1;
    }
    CloseHandle(process.hThread);
    DWORD exit_code = 0;
    if (WaitForSingleObject(process.hProcess, 120000) != WAIT_OBJECT_0) {
        TerminateProcess(process.hProcess, 1);  // the process this test started, by its handle
    }
    GetExitCodeProcess(process.hProcess, &exit_code);
    CloseHandle(process.hProcess);
    return static_cast<int>(exit_code);
}

}  // namespace

int main() {
    wchar_t copy[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"RESURVARIUM_GAME_COPY", copy, MAX_PATH)) {
        std::printf("skip: RESURVARIUM_GAME_COPY is not set (a Survarium 0.69d folder, only read)\n");
        return SKIPPED;
    }
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);  // no loader or crash boxes from the started game
    wchar_t own[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, own, MAX_PATH);
    fs::path build = fs::path(own).parent_path();
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path root = fs::path(temp) / L"resurvarium_selftest";
    fs::remove_all(root);
    fs::path steam = root / L"Steam" / L"Survarium";
    fs::create_directories(steam / L"game" / L"binaries");
    fs::copy(fs::path(copy) / L"game" / L"binaries" / L"x64", steam / L"game" / L"binaries" / L"x64",
             fs::copy_options::recursive);
    fs::copy_file(fs::path(copy) / L"launcher.cfg", steam / L"launcher.cfg");
    // the archives themselves are not needed (gigabytes): one stand-in, so the folder lists like a real one
    std::ofstream(steam / L"game" / L"resources.00.db", std::ios::binary) << "little-endian" << std::string(64, '\0');
    expect(core::sha256_hex(core::read_file(steam / L"game" / L"binaries" / L"x64" / L"survarium.exe")) ==
               KNOWN_EXE_SHA256,
           "the copy is the 0.69d build");

    // the proxy: the launcher's folder from the copy, then the self-test as the launcher runs it
    std::string proxy = core::read_file(build / L"proxy" / L"vostok_scaleform.dll");
    fs::path folder = root / L"Resurvarium" / L"Survarium";
    update::Request request;
    request.source = steam;
    request.folder = folder;
    request.extras = runtime_files::extras(proxy);
    files::Hashes hashes(root / L"hashes.txt");
    std::atomic<bool> cancel{false};
    update::Summary summary;
    Result built = update::run(request, hashes, staging::network(), quiet, cancel, summary);
    expect(built.ok && summary.linked > 0, "the launcher's folder from the copy (" + std::to_string(summary.linked) +
                                               " links): " + built.detail);
    runtime_files::Config config;
    config.log = root / L"hook_plain.log";
    Result plain = runtime_files::self_test(folder, config, core::sha256_hex(proxy));
    expect(plain.ok, "proxy self-test without packages: " + plain.detail);
    std::string plain_log = core::read_file(root / L"hook_plain.log");
    expect(plain_log.find("switched off") == std::string::npos, "no feature is switched off unless the release says so");
    // the release's kill switch in the real client: the named feature's install never runs, the self-test still passes
    config.features_off = {"victory_banner"};
    config.log = root / L"hook_switched.log";
    Result switched = runtime_files::self_test(folder, config, core::sha256_hex(proxy));
    std::string switched_log = core::read_file(root / L"hook_switched.log");
    expect(switched.ok && switched_log.find("feature 'victory_banner' is switched off by the release list") !=
                              std::string::npos,
           "proxy self-test with a feature switched off: " + switched.detail);
    config.features_off.clear();
    std::string archive = "little-endian" + std::string(1024, '\0');  // the header the mount check reads
    std::ofstream(root / L"package.db", std::ios::binary) << archive;
    config.packages = {root / L"package.db"};
    config.log = root / L"hook_package.log";
    Result packaged = runtime_files::self_test(folder, config, core::sha256_hex(proxy));
    expect(packaged.ok, "proxy self-test with a package: " + packaged.detail);
    std::ofstream(root / L"broken.db", std::ios::binary) << "not an archive at all, no header";
    config.packages = {root / L"broken.db"};
    config.log = root / L"hook_broken.log";
    Result broken = runtime_files::self_test(folder, config, core::sha256_hex(proxy));
    expect(!broken.ok && broken.problem == "selftest", "a package that is no archive fails the self-test");
    expect(!fs::exists(folder / L"game" / L"binaries" / L"x64" / L"runtime_selftest.cfg") &&
               !fs::exists(folder / L"game" / L"binaries" / L"x64" / L"runtime.cfg"),
           "the self-test leaves no settings behind");
    std::printf("%s", core::read_file(root / L"hook_package.log").c_str());

    // the starter: the injected DLL with environment settings
    std::wstring starter = L"\"" + (build / L"resurvarium.exe").wstring() + L"\" --selftest --game \"" +
                           steam.wstring() + L"\" --data \"" + (root / L"data").wstring() + L"\" --log \"" +
                           (root / L"starter_game_log.txt").wstring() + L"\"";
    expect(run(starter, build) == 0, "starter self-test (injected runtime, no packages)");

    fs::remove_all(root);
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
