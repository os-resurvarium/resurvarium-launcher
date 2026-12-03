#include "runtime_files.h"

#include <windows.h>

#include <cstdio>

#include "../common.h"
#include "../core.h"
#include "disk.h"
#include "files.h"
#include "owned.h"

namespace fs = std::filesystem;

namespace runtime_files {

namespace {

fs::path in(const fs::path& folder, const char* relative) {
    return (folder / fs::u8path(relative)).make_preferred();
}

Result record_config(const fs::path& folder, bool present) {
    owned::Record record;
    if (!owned::read(folder, record)) {
        return Result::success();  // not a folder of ours (tests write into plain folders)
    }
    bool listed = record.files.count(CONFIG) > 0;
    if (listed == present) {
        return Result::success();
    }
    if (present) {
        record.files.insert(CONFIG);
    } else {
        record.files.erase(CONFIG);
    }
    return owned::write(folder, record);
}

}  // namespace

std::vector<update::Extra> extras(const std::string& proxy_bytes) {
    update::Extra proxy;
    proxy.entry.path = PROXY;
    proxy.bytes = proxy_bytes;
    update::Extra original;
    original.entry.path = ORIGINAL;
    original.entry.sha256 = KNOWN_SCALEFORM_SHA256;
    original.from = PROXY;  // the source holds Steam's DLL under the proxy's name
    return {original, proxy};
}

constexpr size_t MATCH_COST_LINE = 1900;  // the runtime refuses values of 2048 characters and more
constexpr size_t MATCH_COST_MAX = 65536;  // the whole table: about 2,600 characters in 2026-12

std::string text(const fs::path& folder, const Config& config) {
    std::string out = "# Resurvarium: the runtime's settings, written by the launcher (runtime/core/settings.h)\n";
    out += "game = " + core::narrow((folder / L"game").make_preferred().wstring()) + "\n";
    out += "release = " + std::to_string(config.release) + "\n";
    out += "checked = " + std::to_string(config.checked) + "\n";
    if (!config.launcher.empty()) {
        out += "launcher = " + core::narrow(config.launcher.wstring()) + "\n";
    }
    if (!config.server.empty()) {
        out += "server = " + config.server + "\n";
    }
    if (!config.localization.empty()) {
        out += "localization = " + config.localization + "\n";
    }
    if (!config.profile.empty()) {
        out += "profile = " + config.profile + "\n";
    }
    int slot = FIRST_SLOT;
    for (const fs::path& package : config.packages) {
        if (slot > LAST_SLOT) {
            break;  // shortcut: 24 packages at most (two-digit slots), until a release needs more
        }
        char name[32];
        sprintf_s(name, "resources.%02d.db", slot++);
        out += std::string("mount = ") + name + " | " + core::narrow(package.wstring()) + "\n";
    }
    for (const std::string& feature : config.features_off) {
        out += "feature_off = " + feature + "\n";
    }
    if (config.steam) {
        out += "steam = 1\n";
    }
    if (!config.log.empty()) {
        out += "log = " + core::narrow(config.log.wstring()) + "\n";
    }
    // match_cost_1, _2 ...: whole ';' parts, each line under the runtime's value limit
    std::string line;
    int number = 1;
    size_t start = 0;
    while (start < config.match_cost.size()) {
        size_t end = config.match_cost.find(';', start);
        std::string part = config.match_cost.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (!line.empty() && line.size() + 1 + part.size() > MATCH_COST_LINE) {
            out += "match_cost_" + std::to_string(number++) + " = " + line + "\n";
            line.clear();
        }
        if (part.size() <= MATCH_COST_LINE) {
            line += (line.empty() ? "" : ";") + part;
        }
        start = end == std::string::npos ? config.match_cost.size() : end + 1;
    }
    if (!line.empty()) {
        out += "match_cost_" + std::to_string(number) + " = " + line + "\n";
    }
    return out;
}

std::string checked_match_cost(const std::string& table) {
    bool clean = table.size() <= MATCH_COST_MAX && table.find_first_not_of("0123456789.;=,/m") == std::string::npos;
    return clean ? table : std::string();
}

Result write(const fs::path& folder, const Config& config) {
    Result written = disk::write_whole(in(folder, CONFIG), text(folder, config));
    return written.ok ? record_config(folder, true) : written;
}

Result remove(const fs::path& folder) {
    if (!disk::remove(in(folder, CONFIG))) {
        return Result::failure("write", "cannot remove " + core::narrow(in(folder, CONFIG).wstring()));
    }
    return record_config(folder, false);
}

Result self_test(const fs::path& folder, const Config& config, const std::string& proxy_sha256, unsigned timeout_ms) {
    fs::path exe = folder / L"game" / L"binaries" / L"x64" / L"survarium.exe";
    // with any DLL but our proxy the game would open its window
    if (files::hash_file(in(folder, PROXY), [](long long) { return true; }) != proxy_sha256 ||
        files::size_of(in(folder, ORIGINAL)) <= 0 || files::size_of(exe) <= 0) {
        return Result::failure("selftest", "the runtime's files are not in place in " + core::narrow(folder.wstring()));
    }
    fs::path test_config = in(folder, TEST_CONFIG);
    Result written = disk::write_whole(test_config, text(folder, config));
    if (!written.ok) {
        return written;
    }
    std::error_code ignored;
    fs::remove(config.log, ignored);
    std::wstring command = L"\"" + exe.wstring() + L"\" " + SELF_TEST_OPTION;
    STARTUPINFOW startup{sizeof(startup)};
    PROCESS_INFORMATION process{};
    BOOL started = CreateProcessW(exe.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
                                  exe.parent_path().c_str(), &startup, &process);
    if (!started) {
        DWORD code = GetLastError();
        disk::remove(test_config);
        return Result::failure("selftest", "the self-test could not start survarium.exe: " + disk::windows_error(code) +
                                               " (an antivirus may block it)");
    }
    CloseHandle(process.hThread);
    bool finished = WaitForSingleObject(process.hProcess, timeout_ms) == WAIT_OBJECT_0;
    DWORD exit_code = 0;
    if (finished) {
        GetExitCodeProcess(process.hProcess, &exit_code);
    } else {
        TerminateProcess(process.hProcess, 1);
        WaitForSingleObject(process.hProcess, 5000);
    }
    CloseHandle(process.hProcess);
    disk::remove(test_config);
    if (!finished) {
        return Result::failure("selftest", "the self-test gave no answer in " + std::to_string(timeout_ms / 1000) +
                                               " s (" + core::narrow(config.log.wstring()) + ")");
    }
    if (exit_code != SELFTEST_PASSED) {
        char code[16];
        sprintf_s(code, "%#lx", exit_code);
        return Result::failure("selftest", std::string("the self-test failed (exit code ") + code +
                                               (exit_code == SELFTEST_FAILED ? ": a check failed" : ": the game did not load the runtime") +
                                               "; details in " + core::narrow(config.log.wstring()) + ")");
    }
    return Result::success();
}

bool proxy_current(const fs::path& folder, const std::string& proxy_sha256) {
    return files::hash_file(in(folder, PROXY), [](long long) { return true; }) == proxy_sha256;
}

bool in_place(const fs::path& folder) {
    return files::size_of(folder / L"game" / L"binaries" / L"x64" / L"survarium.exe") > 0 &&
           files::size_of(in(folder, PROXY)) > 0 && files::size_of(in(folder, ORIGINAL)) > 0;
}

Result restore(const fs::path& folder) {
    fs::path proxy = in(folder, PROXY);
    fs::path original = in(folder, ORIGINAL);
    if (GetFileAttributesW(original.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (!disk::remove(proxy) || !disk::rename(original, proxy)) {
            return Result::failure("write", "cannot put the original vostok_scaleform.dll back: " +
                                                disk::windows_error(GetLastError()) + " (is the game still running?)");
        }
    }
    disk::remove(in(folder, TEST_CONFIG));
    Result removed = runtime_files::remove(folder);
    if (!removed.ok) {
        return removed;
    }
    owned::Record record;
    if (owned::read(folder, record) && record.files.erase(ORIGINAL)) {
        return owned::write(folder, record);
    }
    return Result::success();
}

}  // namespace runtime_files
