// One thread owns Discord's local RPC pipe: it writes the latest status and reads without blocking.
#include "discord.h"
#include <windows.h>
#include <cstdint>
#include <mutex>
#include <thread>
#include "app_state.h"
#include "endpoints.h"
#include "json.h"

namespace discord {
namespace {

// The Discord application's Rich Presence art must be named logo, faction_1 .. faction_4.
constexpr uint32_t OP_HANDSHAKE = 0;
constexpr uint32_t OP_FRAME = 1;
constexpr uint32_t OP_PING = 3;
constexpr uint32_t OP_PONG = 4;
constexpr uint32_t MAX_FRAME = 64 * 1024;
constexpr DWORD TICK_MS = 250;
constexpr ULONGLONG RETRY_MS = 10000;  // Discord closed: look for it again this often

std::mutex lock;  // guards pending and changed (the window's thread sets them)
std::string pending;
bool changed = false;
std::function<void(const std::string&)> joined;
HANDLE pipe = INVALID_HANDLE_VALUE;  // the thread's only
int nonce = 0;
std::string last_note;  // the last Discord line logged: each is written once, when it changes

void note(const std::string& text) {
    if (text != last_note) {
        last_note = text;
        log_line("discord: " + text);
    }
}

void disconnect() {
    if (pipe != INVALID_HANDLE_VALUE) {
        CloseHandle(pipe);
        pipe = INVALID_HANDLE_VALUE;
    }
}

bool write_frame(uint32_t opcode, const std::string& body) {
    uint32_t header[2] = {opcode, (uint32_t)body.size()};
    std::string frame((const char*)header, sizeof(header));
    frame += body;
    DWORD written = 0;
    return WriteFile(pipe, frame.data(), (DWORD)frame.size(), &written, nullptr) && written == frame.size();
}

bool read_exactly(void* into, DWORD size) {
    DWORD got = 0;
    return size == 0 || (ReadFile(pipe, into, size, &got, nullptr) && got == size);
}

// False when the pipe closed or Discord closed it (op 2, e.g. a wrong application id).
bool read_frame() {
    uint32_t header[2] = {};
    if (!read_exactly(header, sizeof(header)) || header[1] > MAX_FRAME) {
        return false;
    }
    std::string body(header[1], '\0');
    if (!read_exactly(body.data(), header[1])) {
        return false;
    }
    if (header[0] == OP_PING) {
        return write_frame(OP_PONG, body);
    }
    if (header[0] != OP_FRAME) {
        note("Discord closed the connection: " + json::string_field(body, "message"));
        return false;
    }
    if (json::string_field(body, "evt") == "ERROR") {
        note("Discord refused " + json::string_field(body, "cmd") + ": " + json::string_field(body, "message"));
    }
    std::string secret = json::string_field(body, "secret");
    // the SUBSCRIBE answer names the event too, but only an event is a DISPATCH
    bool join = json::string_field(body, "cmd") == "DISPATCH" && json::string_field(body, "evt") == "ACTIVITY_JOIN";
    if (join && !secret.empty() && joined) {
        joined(secret);
    }
    return true;
}

std::string command(const std::string& name, const std::string& rest) {
    return "{\"cmd\":\"" + name + "\"" + rest + ",\"nonce\":\"" + std::to_string(++nonce) + "\"}";
}

bool connect() {
    for (int index = 0; index < 10 && pipe == INVALID_HANDLE_VALUE; index++) {
        std::wstring name = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(index);
        // identification only: a program posing as Discord's pipe server cannot act as this user
        pipe = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                           SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    }
    if (pipe == INVALID_HANDLE_VALUE) {
        note("Discord is not running (no discord-ipc pipe)");
        return false;
    }
    std::string hello = std::string("{\"v\":1,\"client_id\":") + json::quote(DISCORD_APPLICATION) + "}";
    // READY comes first; the subscription's answer is read with the rest
    if (write_frame(OP_HANDSHAKE, hello) && read_frame() &&
        write_frame(OP_FRAME, command("SUBSCRIBE", ",\"evt\":\"ACTIVITY_JOIN\""))) {
        note("connected");
        return true;
    }
    note("the handshake failed");
    disconnect();
    return false;
}

bool drain() {
    for (;;) {
        DWORD waiting = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &waiting, nullptr)) {
            return false;
        }
        if (waiting < 8) {
            return true;
        }
        if (!read_frame()) {
            return false;
        }
    }
}

void run() {
    ULONGLONG last_try = 0;
    for (;;) {
        if (pipe == INVALID_HANDLE_VALUE && GetTickCount64() - last_try >= RETRY_MS) {
            last_try = GetTickCount64();
            if (connect()) {
                std::lock_guard<std::mutex> guard(lock);
                changed = true;  // a new connection: the current status again
            }
        }
        if (pipe != INVALID_HANDLE_VALUE) {
            std::string activity;
            bool send = false;
            {
                std::lock_guard<std::mutex> guard(lock);
                send = changed;
                activity = pending;
                changed = false;
            }
            std::string args = "{\"pid\":" + std::to_string(GetCurrentProcessId()) +
                               (activity.empty() ? "" : ",\"activity\":" + activity) + "}";
            if (send) {
                note(activity.empty() ? "status cleared" : "status sent: " + json::string_field(activity, "details"));
            }
            bool alive = (!send || write_frame(OP_FRAME, command("SET_ACTIVITY", ",\"args\":" + args))) && drain();
            if (!alive) {
                disconnect();
                std::lock_guard<std::mutex> guard(lock);
                changed = send || changed;  // sent again on the next connection
            }
        }
        Sleep(TICK_MS);
    }
}

}  // namespace

void start(std::function<void(const std::string&)> on_join) {
    if (DISCORD_APPLICATION[0] == '\0') {
        return;  // a build without a Discord application shows no status
    }
    joined = std::move(on_join);
    std::thread(run).detach();
}

void set(const std::string& activity) {
    std::lock_guard<std::mutex> guard(lock);
    changed = changed || activity != pending;
    pending = activity;
}

}  // namespace discord
