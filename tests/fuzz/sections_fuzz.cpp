// Fuzz target: what the launcher reads after a release's packages (entries, check values, feature switches:
// src/app/entries.h, release.h, json.h) and from the network during the connection check (reach.h). Whatever the
// bytes, what comes out keeps the rules the rest of the launcher relies on.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "../../src/app/entries.h"
#include "../../src/app/json.h"
#include "../../src/app/reach.h"
#include "../../src/app/release.h"

namespace {

void require(bool holds) {
    if (!holds) {
        abort();
    }
}

bool valid_port(int port) {
    return port > 0 && port <= 65535;
}

void check_entries(const std::string& text) {
    std::vector<entries::Entry> list = entries::listed(text);
    require(list.size() <= 8);
    for (const entries::Entry& entry : list) {
        // the name reaches launcher.cfg and the page, the host the game's command line
        require(entries::valid_name(entry.name) && !entry.host.empty());
        require(entry.host.find_first_of(" \t\r\n\"'") == std::string::npos);
        require(valid_port(entry.login) && valid_port(entry.lobby));
        require(!entry.match.empty() && entry.match.size() <= 16);
        for (int port : entry.match) {
            require(valid_port(port));
        }
    }
    entries::Policy policy = entries::policy(text);
    require(policy.timeout_ms >= 200 && policy.timeout_ms <= 10000 && policy.pings >= 1 && policy.pings <= 16);
    require(policy.large_pings >= 0 && policy.large_pings <= 8 && policy.large_bytes >= 64 && policy.large_bytes <= 1232);
    require(policy.loss_step >= 1 && policy.delay_step_ms >= 1 && policy.retry_days >= 0 && policy.valid_minutes >= 0);
}

void check_switches(const std::string& text) {
    for (const std::string& name : release::features_off(text, "1.3.0")) {
        // the name becomes a line of runtime.cfg: nothing in it may start another line or key
        require(!name.empty() && name.size() <= 40);
        require(name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos);
    }
}

void check_probe(const std::string& text) {
    reach::Packet packet;
    if (reach::parse(text, packet)) {
        reach::Packet again;
        require(reach::parse(reach::build(packet, text.size()), again));
        require(again.kind == packet.kind && again.sequence == packet.sequence && again.number == packet.number &&
                again.cookie == packet.cookie && again.milliseconds == packet.milliseconds);
    }
    reach::Trouble trouble = reach::trouble_from(text);
    for (const std::string& name : trouble.entries) {
        require(entries::valid_name(name));
    }
    reach::log_signed_in(text);
    reach::log_lobby_opened(text);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string text(reinterpret_cast<const char*>(data), size);
    check_entries(text);
    check_switches(text);
    check_probe(text);
    json::nested_field(text, "entries");
    json::objects(text);
    json::int_list(text, "match");
    return 0;
}
