#include "entries.h"

#include <algorithm>

#include "json.h"
#include "settings.h"

namespace entries {

namespace {

constexpr long long ENTRIES_FORMAT = 1;
constexpr size_t MAX_ENTRIES = 8;
constexpr size_t MAX_MATCH_PORTS = 16;

bool valid_port(long long port) {
    return port > 0 && port <= 65535;
}

// The value of `key` when it lies within the range, else the launcher's own default.
int within(const std::string& object, const char* key, int fallback, int lowest, int highest) {
    long long value = json::int_field(object, key, fallback);
    return value >= lowest && value <= highest ? static_cast<int>(value) : fallback;
}

bool read_entry(const std::string& object, Entry& entry) {
    entry.name = json::string_field(object, "name");
    entry.host = json::string_field(object, "host");
    long long login = json::int_field(object, "login", 0);
    long long lobby = json::int_field(object, "lobby", 0);
    std::vector<long long> match = json::int_list(object, "match");
    bool ports_ok = valid_port(login) && valid_port(lobby) && !match.empty() && match.size() <= MAX_MATCH_PORTS &&
                    std::all_of(match.begin(), match.end(), valid_port);
    // the host reaches the game's command line: the same rule as a server the player types
    if (!valid_name(entry.name) || !ports_ok || !settings::valid_server(entry.host + ":" + std::to_string(login))) {
        return false;
    }
    entry.login = static_cast<int>(login);
    entry.lobby = static_cast<int>(lobby);
    for (long long port : match) {
        entry.match.push_back(static_cast<int>(port));
    }
    return true;
}

}  // namespace

bool valid_name(const std::string& name) {
    return !name.empty() && name.size() <= 20 &&
           name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_-") == std::string::npos;
}

std::vector<Entry> listed(const std::string& signed_body) {
    std::vector<Entry> found;
    // a later launcher may read a newer shape: this one then plays through the build's own server, unchecked
    if (json::int_field(signed_body, "entries_format", ENTRIES_FORMAT) != ENTRIES_FORMAT) {
        return found;
    }
    for (const std::string& object : json::objects(json::nested_field(signed_body, "entries"))) {
        Entry entry;
        bool twice = std::any_of(found.begin(), found.end(), [&](const Entry& earlier) {
            return earlier.name == json::string_field(object, "name");
        });
        if (found.size() < MAX_ENTRIES && !twice && read_entry(object, entry)) {
            found.push_back(entry);
        }
    }
    return found;
}

Policy policy(const std::string& signed_body) {
    Policy values;
    std::string object = json::nested_field(signed_body, "check");
    values.timeout_ms = within(object, "timeout_ms", values.timeout_ms, 200, 10000);
    values.pings = within(object, "pings", values.pings, 1, 16);
    values.large_pings = within(object, "large_pings", values.large_pings, 0, 8);
    values.large_bytes = within(object, "large_bytes", values.large_bytes, 64, 1232);
    values.valid_minutes = within(object, "valid_minutes", values.valid_minutes, 0, 1440);
    values.loss_step = within(object, "loss_step", values.loss_step, 1, 100);
    values.delay_step_ms = within(object, "delay_step_ms", values.delay_step_ms, 1, 1000);
    values.retry_days = within(object, "retry_days", values.retry_days, 0, 365);
    return values;
}

std::string server_of(const Entry& entry) {
    return entry.host + ":" + std::to_string(entry.login);
}

bool custom_server(const Choice& choice, const std::vector<Entry>& list) {
    if (choice.server == choice.default_server) {
        return false;
    }
    return std::none_of(list.begin(), list.end(), [&](const Entry& entry) {
        return server_of(entry) == choice.server;
    });
}

std::string fixed_entry(const Choice& choice, const std::vector<Entry>& list) {
    for (const Entry& entry : list) {
        bool by_name = choice.entry == entry.name;
        bool by_line = choice.entry == "auto" && choice.server != choice.default_server &&
                       server_of(entry) == choice.server;
        if (by_name || by_line) {
            return entry.name;
        }
    }
    return "";
}

std::string start_entry(const Choice& choice, const std::vector<Entry>& list, const std::string& measured) {
    if (list.empty() || custom_server(choice, list)) {
        return "";
    }
    if (!measured.empty()) {
        return measured;
    }
    std::string fixed = fixed_entry(choice, list);
    return fixed.empty() ? list.front().name : fixed;
}

std::string start_server(const Choice& choice, const std::vector<Entry>& list, const std::string& measured) {
    std::string name = start_entry(choice, list, measured);
    for (const Entry& entry : list) {
        if (!name.empty() && entry.name == name) {
            return server_of(entry);
        }
    }
    return choice.server;
}

}  // namespace entries
