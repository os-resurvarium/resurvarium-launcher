// The development starter: injects resurvarium_hook.dll into the game, with optional mods. Not part of a release.
//   resurvarium.exe [--game <Survarium folder>] [--server host[:port]] [--mods <folder>] [--data <folder>] [--selftest]
// resurvarium.cfg next to this exe takes the same keys (and profile, args, log, localization); flags win.
#include <windows.h>
#include <bcrypt.h>
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#include "common.h"
#include "core.h"
#include "endpoints.h"

namespace fs = std::filesystem;
using core::language_of;
using core::narrow;
using core::own_folder;
using core::read_file;
using core::sha256_hex;
using core::widen;

namespace {

void say(const std::string& text) {
    printf("%s\n", text.c_str());
    fflush(stdout);
}

int fail(const std::string& text) {
    say("ERROR: " + text);
    return 1;
}

std::string trim(const std::string& text) {
    size_t start = text.find_first_not_of(" \t\r\n");
    size_t end = text.find_last_not_of(" \t\r\n");
    return start == std::string::npos ? std::string() : text.substr(start, end - start + 1);
}

std::map<std::string, std::string> read_config(const fs::path& path) {
    std::map<std::string, std::string> values;
    std::ifstream file(path);
    std::string line;
    while (std::getline(file, line)) {
        line = trim(line);
        size_t equals = line.find('=');
        if (line.empty() || line[0] == '#' || equals == std::string::npos) {
            continue;
        }
        values[trim(line.substr(0, equals))] = trim(line.substr(equals + 1));
    }
    return values;
}

// The engine's per-file checksum: CRC-32 table, register starts at 0, no XOR-out, bits reversed.
uint32_t archive_crc(const std::string& data) {
    static uint32_t table[256];
    static bool ready = false;
    if (!ready) {
        for (uint32_t value = 0; value < 256; value++) {
            uint32_t entry = value;
            for (int bit = 0; bit < 8; bit++) {
                entry = (entry & 1) ? (entry >> 1) ^ 0xEDB88320u : entry >> 1;
            }
            table[value] = entry;
        }
        ready = true;
    }
    uint32_t reg = 0;
    for (unsigned char byte : data) {
        reg = table[(reg ^ byte) & 0xFF] ^ (reg >> 8);
    }
    uint32_t reversed = 0;
    for (int bit = 0; bit < 32; bit++) {
        reversed |= ((reg >> bit) & 1u) << (31 - bit);
    }
    return reversed;
}

struct TreeNode {
    std::map<std::string, TreeNode> children;  // sorted by name, as the engine's tables are
    const std::string* body = nullptr;         // set for a file
};

void put64(std::vector<uint8_t>& buffer, size_t at, uint64_t value) {
    memcpy(buffer.data() + at, &value, 8);
}

void put32(std::vector<uint8_t>& buffer, size_t at, uint32_t value) {
    memcpy(buffer.data() + at, &value, 4);
}

uint64_t get64(const std::vector<uint8_t>& buffer, size_t at) {
    uint64_t value = 0;
    memcpy(&value, buffer.data() + at, 8);
    return value;
}

// A resources.NN.db: 0x18 header, records, a 256-byte signature slot (zeros: the hook turns the check off), the data.
// Record: +0 size | +8 data offset / first child | +0x10 crc | +0x30 next sibling | +0x38 parent - 0x10 | +0x48 flags
// (0x0d root, 0x05 folder, 0x04 file) | +0x4b name (root: a 0x105-byte field). Paths are relative to resources/.
std::string build_archive(const std::map<std::string, std::string>& files) {
    TreeNode root_node;
    for (const auto& [path, body] : files) {
        TreeNode* node = &root_node;
        size_t start = 0;
        size_t slash = path.find('/');
        while (slash != std::string::npos) {
            node = &node->children[path.substr(start, slash - start)];
            start = slash + 1;
            slash = path.find('/', start);
        }
        node->children[path.substr(start)].body = &body;
    }
    std::vector<uint8_t> table(0x3b8, 0);
    std::vector<uint8_t> data;
    std::vector<size_t> fixups;
    uint32_t count = 0;
    auto add = [&](const std::string& name, size_t parent, uint8_t flags, bool is_root) {
        size_t record = table.size();
        count++;
        table.resize(record + 0x4b, 0);
        if (is_root) {
            table.resize(table.size() + 0x105, 0);
        } else {
            table.insert(table.end(), name.begin(), name.end());
            table.push_back(0);
        }
        put64(table, record + 0x38, parent ? parent - 0x10 : 0);
        table[record + 0x48] = flags;
        return record;
    };
    std::function<void(const TreeNode&, size_t)> walk = [&](const TreeNode& node, size_t base) {
        size_t previous = 0;
        bool first = true;
        for (const auto& [name, child] : node.children) {
            size_t record = 0;
            if (!child.body) {
                record = add(name, base, 0x05, false);
                walk(child, record);
            } else {
                record = add(name, base, 0x04, false);
                put64(table, record, child.body->size());
                put64(table, record + 8, data.size());
                put32(table, record + 0x10, archive_crc(*child.body));
                fixups.push_back(record);
                data.insert(data.end(), child.body->begin(), child.body->end());
            }
            if (first) {
                put64(table, base + 8, record);
            } else {
                put64(table, previous + 0x30, record);
            }
            previous = record;
            first = false;
        }
    };
    size_t root = add("", 0, 0x0d, true);
    walk(root_node, root);
    table.resize(table.size() + (8 - table.size() % 8) % 8, 0);
    uint64_t data_start = table.size() + 256;
    for (size_t record : fixups) {
        put64(table, record + 8, get64(table, record + 8) + data_start);
    }
    const char magic[] = "little-endian";
    memset(table.data(), 0, 16);
    memcpy(table.data(), magic, sizeof(magic) - 1);
    put32(table, 0x10, count);
    put32(table, 0x14, (uint32_t)(table.size() - 0x18));
    put64(table, 0x58, root);
    put32(table, 0x74, 2);
    std::string out(table.begin(), table.end());
    out.append(256, '\0');
    out.append(data.begin(), data.end());
    return out;
}

// Rebuilt only when a file changed (count, size, newest time).
bool pack_folder(const fs::path& folder, const fs::path& archive, std::string& message) {
    std::map<std::string, std::string> files;
    uint64_t total = 0;
    long long newest = 0;
    for (const auto& entry : fs::recursive_directory_iterator(folder)) {
        if (!entry.is_regular_file()) {
            continue;
        }
        std::string relative = narrow(fs::relative(entry.path(), folder).wstring());
        std::replace(relative.begin(), relative.end(), '\\', '/');
        files[relative] = std::string();
        total += entry.file_size();
        newest = std::max<long long>(newest, entry.last_write_time().time_since_epoch().count());
    }
    if (files.empty()) {
        message = "empty, skipped";
        return false;
    }
    std::string stamp = std::to_string(files.size()) + " " + std::to_string(total) + " " + std::to_string(newest);
    fs::path stamp_path = archive;
    stamp_path += L".stamp";
    if (fs::exists(archive) && read_file(stamp_path) == stamp) {
        message = std::to_string(files.size()) + " files (cached)";
        return true;
    }
    for (auto& [relative, body] : files) {
        body = read_file(folder / fs::u8path(relative));
    }
    std::string bytes = build_archive(files);
    std::ofstream(archive, std::ios::binary).write(bytes.data(), (std::streamsize)bytes.size());
    std::ofstream(stamp_path, std::ios::binary) << stamp;
    message = std::to_string(files.size()) + " files packed";
    return true;
}

struct RemoteImage {
    uint64_t entry = 0;
};

bool read_remote(HANDLE process, uint64_t address, void* out, size_t size) {
    SIZE_T got = 0;
    return ReadProcessMemory(process, (void*)address, out, size, &got) && got == size;
}

bool write_remote(HANDLE process, uint64_t address, const void* data, size_t size) {
    SIZE_T done = 0;
    return WriteProcessMemory(process, (void*)address, data, size, &done) && done == size;
}

void emit(std::vector<uint8_t>& code, std::initializer_list<uint8_t> bytes) {
    code.insert(code.end(), bytes);
}

void emit64(std::vector<uint8_t>& code, uint64_t value) {
    for (int shift = 0; shift < 64; shift += 8) {
        code.push_back((uint8_t)(value >> shift));
    }
}

void emit32(std::vector<uint8_t>& code, uint32_t value) {
    for (int shift = 0; shift < 32; shift += 8) {
        code.push_back((uint8_t)(value >> shift));
    }
}

// The entry jumps to a stub that loads the hook and restores the entry, so every patch precedes the game's CRT start-up.
bool inject(HANDLE process, HANDLE /* thread: unused, the stub resumes at the entry */, const fs::path& dll, std::string& message) {
    uint8_t headers[0x400];
    if (!read_remote(process, IMAGE_BASE, headers, sizeof(headers)) || headers[0] != 'M' || headers[1] != 'Z') {
        message = "game image not at its fixed base";
        return false;
    }
    uint32_t pe_offset = *(uint32_t*)(headers + 0x3c);
    uint64_t entry = IMAGE_BASE + *(uint32_t*)(headers + pe_offset + 0x28);
    uint8_t original[12];
    if (!read_remote(process, entry, original, sizeof(original))) {
        message = "cannot read the entry point";
        return false;
    }
    HMODULE kernel = GetModuleHandleW(L"kernel32.dll");
    if (!kernel) {
        message = "kernel32 not found";
        return false;
    }
    uint64_t load_library = (uint64_t)GetProcAddress(kernel, "LoadLibraryW");
    uint64_t virtual_protect = (uint64_t)GetProcAddress(kernel, "VirtualProtect");
    std::wstring dll_path = dll.wstring();
    size_t page = 0x1000;
    auto remote = (uint64_t)VirtualAllocEx(process, nullptr, page, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!remote) {
        message = "cannot allocate the start stub";
        return false;
    }
    uint64_t path_at = remote + 0x200;
    uint64_t scratch_at = remote + 0x1f0;
    std::vector<uint8_t> code;
    emit(code, {0x51, 0x52, 0x41, 0x50, 0x41, 0x51});  // push rcx, rdx, r8, r9
    emit(code, {0x48, 0x83, 0xEC, 0x28});              // sub rsp, 0x28 (aligned, shadow space)
    emit(code, {0x48, 0xB9});                          // mov rcx, path
    emit64(code, path_at);
    emit(code, {0x48, 0xB8});  // mov rax, LoadLibraryW
    emit64(code, load_library);
    emit(code, {0xFF, 0xD0});  // call rax
    emit(code, {0x48, 0xB8});  // mov rax, entry
    emit64(code, entry);
    emit(code, {0x48, 0xBA});  // mov rdx, original[0..8]
    emit64(code, *(uint64_t*)original);
    emit(code, {0x48, 0x89, 0x10});  // mov [rax], rdx
    emit(code, {0xBA});              // mov edx, original[8..12]
    emit32(code, *(uint32_t*)(original + 8));
    emit(code, {0x89, 0x50, 0x08});  // mov [rax+8], edx
    emit(code, {0x48, 0xB9});        // mov rcx, entry
    emit64(code, entry);
    emit(code, {0xBA, 0x0C, 0x00, 0x00, 0x00});        // mov edx, 12
    emit(code, {0x41, 0xB8, 0x20, 0x00, 0x00, 0x00});  // mov r8d, PAGE_EXECUTE_READ
    emit(code, {0x49, 0xB9});                          // mov r9, &scratch
    emit64(code, scratch_at);
    emit(code, {0x48, 0xB8});  // mov rax, VirtualProtect
    emit64(code, virtual_protect);
    emit(code, {0xFF, 0xD0});              // call rax
    emit(code, {0x48, 0x83, 0xC4, 0x28});  // add rsp, 0x28
    emit(code, {0x41, 0x59, 0x41, 0x58, 0x5A, 0x59});  // pop r9, r8, rdx, rcx
    emit(code, {0x48, 0xB8});                          // mov rax, entry
    emit64(code, entry);
    emit(code, {0xFF, 0xE0});  // jmp rax
    std::vector<uint8_t> path_bytes((uint8_t*)dll_path.c_str(), (uint8_t*)(dll_path.c_str() + dll_path.size() + 1));
    if (code.size() > 0x1f0 || path_bytes.size() > page - 0x200 || !write_remote(process, remote, code.data(), code.size()) ||
        !write_remote(process, path_at, path_bytes.data(), path_bytes.size())) {
        message = "cannot write the start stub";
        return false;
    }
    std::vector<uint8_t> jump;
    emit(jump, {0x48, 0xB8});  // mov rax, stub
    emit64(jump, remote);
    emit(jump, {0xFF, 0xE0});  // jmp rax
    DWORD old_protection = 0;
    if (!VirtualProtectEx(process, (void*)entry, jump.size(), PAGE_EXECUTE_READWRITE, &old_protection) ||
        !write_remote(process, entry, jump.data(), jump.size())) {
        message = "cannot write the entry jump";
        return false;
    }
    FlushInstructionCache(process, (void*)entry, jump.size());
    char text[96];
    sprintf_s(text, "entry %#llx -> start stub %#llx", (unsigned long long)entry, (unsigned long long)remote);
    message = text;
    return true;
}

}  // namespace

// texts.tsv: a header "key<TAB>english<TAB>russian...", then one row per key; English when the language has no column.
void collect_texts(const fs::path& mod, const std::string& language, std::string& out) {
    std::ifstream in(mod / L"texts.tsv", std::ios::binary);
    std::string line;
    if (!std::getline(in, line)) {
        return;
    }
    auto cells = [](std::string text) {
        if (!text.empty() && text.back() == '\r') {
            text.pop_back();
        }
        std::vector<std::string> found;
        std::stringstream stream(text);
        std::string cell;
        while (std::getline(stream, cell, '\t')) {
            found.push_back(cell);
        }
        return found;
    };
    std::vector<std::string> header = cells(line);
    auto named = std::find(header.begin(), header.end(), language);
    size_t column = named == header.end() ? 1 : (size_t)(named - header.begin());
    while (std::getline(in, line)) {
        std::vector<std::string> row = cells(line);
        if (row.size() > column && !row[0].empty()) {
            out += row[0] + '\t' + row[column] + '\n';
        }
    }
}

int wmain(int argc, wchar_t** argv) {
    fs::path here = own_folder();
    auto config = read_config(here / L"resurvarium.cfg");
    bool selftest = false;
    for (int index = 1; index < argc; index++) {
        std::wstring flag = argv[index];
        if (flag == L"--selftest") {
            selftest = true;
        } else if (flag.rfind(L"--", 0) == 0 && index + 1 < argc) {
            config[narrow(flag.substr(2))] = narrow(argv[++index]);
        }
    }
    fs::path survarium = config.count("game") ? fs::u8path(config["game"]) : here;
    survarium = fs::absolute(survarium).make_preferred();  // the hook compares the game's own backslash paths
    fs::path game_dir = survarium / L"game";
    fs::path exe = game_dir / L"binaries" / L"x64" / L"survarium.exe";
    if (!fs::exists(exe)) {
        return fail("no game at " + narrow(survarium.wstring()) + " (set game = <Survarium folder> in resurvarium.cfg)");
    }
    char* local_app_data = nullptr;
    size_t ignored = 0;
    _dupenv_s(&local_app_data, &ignored, "LOCALAPPDATA");
    fs::path data = config.count("data") ? fs::u8path(config["data"]) : fs::u8path(std::string(local_app_data ? local_app_data : ".")) / L"Resurvarium";
    free(local_app_data);
    bool use_mods = config.count("mods") && !config["mods"].empty();
    fs::path mods = use_mods ? fs::u8path(config["mods"]) : fs::path();
    if (use_mods) {
        fs::create_directories(mods);
    }
    fs::create_directories(data / L"cache");
    fs::create_directories(data / L"session");

    std::string exe_hash = sha256_hex(read_file(exe));
    if (exe_hash != KNOWN_EXE_SHA256) {
        return fail("survarium.exe is not the Steam 0.69d build the patches are made for (sha256 " + exe_hash + ")");
    }
    say("game: " + narrow(survarium.wstring()) + " (0.69d, sha256 ok)");

    // a name starting with '_' or '.' is switched off
    std::vector<fs::path> entries;
    if (!use_mods) {
        say("base game: no mods");
    }
    for (const auto& entry : use_mods ? fs::directory_iterator(mods) : fs::directory_iterator()) {
        std::wstring name = entry.path().filename().wstring();
        bool archive = entry.is_regular_file() && entry.path().extension() == L".db";
        if ((archive || entry.is_directory()) && name[0] != L'_' && name[0] != L'.') {
            entries.push_back(entry.path());
        }
    }
    std::sort(entries.begin(), entries.end());
    // folders next to the starter, mounted before the mods: a build of your own ships its own content there
    fs::path first_mounts = here / L"first_mounts";
    std::vector<fs::path> built_in;
    for (const auto& entry : fs::is_directory(first_mounts) ? fs::directory_iterator(first_mounts) : fs::directory_iterator()) {
        if (entry.is_directory()) {
            built_in.push_back(entry.path());
        }
    }
    std::sort(built_in.begin(), built_in.end());
    entries.insert(entries.begin(), built_in.begin(), built_in.end());
    std::ofstream mount_list(data / L"session" / L"mounts.txt", std::ios::binary);
    std::string language = config.count("localization") ? config["localization"] : language_of(survarium / L"launcher.cfg");
    std::string texts;
    int slot = FIRST_MOD_SLOT;
    for (const fs::path& entry : entries) {
        if (slot > LAST_MOD_SLOT) {
            say("mods: more than " + std::to_string(LAST_MOD_SLOT - FIRST_MOD_SLOT + 1) + ", the rest are not loaded");
            break;
        }
        fs::path archive = entry;
        std::string message = "archive";
        if (fs::is_directory(entry)) {
            collect_texts(entry, language, texts);
            archive = data / L"cache" / (entry.filename().wstring() + L".db");
            if (!pack_folder(entry, archive, message)) {
                say("mod " + narrow(entry.filename().wstring()) + ": " + message);
                continue;
            }
        }
        char name[32];
        sprintf_s(name, "resources.%02d.db", slot++);
        mount_list << name << '\t' << narrow(fs::absolute(archive).wstring()) << '\n';
        say(std::string("mod ") + narrow(entry.filename().wstring()) + " -> " + name + " (" + message + ")");
    }
    mount_list.close();
    std::ofstream(data / L"session" / L"texts.txt", std::ios::binary) << texts;

    fs::path hook = here / L"resurvarium_hook.dll";
    if (!fs::exists(hook)) {
        return fail("resurvarium_hook.dll missing next to resurvarium.exe");
    }
    fs::path hook_log = data / L"session" / L"hook.log";
    fs::remove(hook_log);
    SetEnvironmentVariableW(ENV_GAME_DIR, game_dir.wstring().c_str());
    SetEnvironmentVariableW(ENV_MOUNTS, (data / L"session" / L"mounts.txt").wstring().c_str());
    SetEnvironmentVariableW(ENV_LOG, hook_log.wstring().c_str());
    SetEnvironmentVariableW(ENV_TEXTS, (data / L"session" / L"texts.txt").wstring().c_str());
    SetEnvironmentVariableW(ENV_SELFTEST, selftest ? L"1" : L"0");

    std::string server = config.count("server") ? config["server"] : std::string(DEFAULT_SERVER);
    if (server.find(':') == std::string::npos) {
        server += ":65000";
    }
    std::string profile = config.count("profile") ? config["profile"] : "Survarium-Steam";
    bool players_profile = profile == "Survarium-Steam";
    std::string command = "\"" + narrow(exe.wstring()) + "\" -product_name=" + profile + " -server=" + server +
                          " -localization=" + language +
                          " -bugtrap_crash_marker -console -log_to_stdout -log_verbosity=" +
                          (players_profile ? "info" : "debug");  // players: debug stalls the game
    if (config.count("args")) {
        command += " " + config["args"];
    }
    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    fs::path game_log_path = config.count("log") ? fs::u8path(config["log"]) : survarium / L"game_log.txt";
    HANDLE game_log = CreateFileW(game_log_path.wstring().c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit,
                                  CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    STARTUPINFOW startup{sizeof(startup)};
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdOutput = game_log;
    startup.hStdError = game_log;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION process{};
    std::wstring command_line = widen(command);
    if (!CreateProcessW(exe.wstring().c_str(), command_line.data(), nullptr, nullptr, TRUE, CREATE_SUSPENDED, nullptr,
                        exe.parent_path().wstring().c_str(), &startup, &process)) {
        return fail("cannot start the game (error " + std::to_string(GetLastError()) + ")");
    }
    std::string message;
    if (!inject(process.hProcess, process.hThread, hook, message)) {
        TerminateProcess(process.hProcess, 1);  // our own paused child, by its handle
        return fail("start stub: " + message);
    }
    say("start stub: " + message);
    ResumeThread(process.hThread);
    if (selftest) {
        if (WaitForSingleObject(process.hProcess, 60000) != WAIT_OBJECT_0) {
            TerminateProcess(process.hProcess, 1);  // a hung, paused game must not stay behind
            say(read_file(hook_log));
            say("SELFTEST FAILED (the game gave no answer in 60 s)");
            return 3;
        }
        DWORD exit_code = 0;
        GetExitCodeProcess(process.hProcess, &exit_code);
        say(read_file(hook_log));
        say(exit_code == SELFTEST_PASSED ? "SELFTEST PASSED" : "SELFTEST FAILED (exit code " + std::to_string(exit_code) + ")");
        return exit_code == SELFTEST_PASSED ? 0 : 2;
    }
    say("game started (pid " + std::to_string(process.dwProcessId) + "); hook log: " + narrow(hook_log.wstring()));
    WaitForSingleObject(process.hProcess, INFINITE);
    CloseHandle(game_log);
    return 0;
}
