#include "reach.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <mutex>
#include <random>
#include <thread>

#include "json.h"

namespace reach {

namespace {

const char MAGIC[] = "RSVREACH";
constexpr size_t MAGIC_BYTES = 8;
constexpr unsigned char VERSION = 1;
constexpr size_t LONGEST_BYTES = 1232;  // the server answers nothing longer
constexpr size_t SEQUENCE_AT = 10;
constexpr size_t MILLISECONDS_AT = 12;
constexpr size_t NUMBER_AT = 16;
constexpr size_t COOKIE_AT = 24;
constexpr unsigned HELLO_EVERY_MS = 250;  // a lost hello is sent again, so one lost packet is not "blocked"
// a ping without its echo by then is sent once more (a lost ping counts only when its second copy is lost too)
constexpr unsigned PING_AGAIN_MS = 250;
constexpr unsigned WAIT_SLICE_MS = 50;

void put_number(std::string& datagram, size_t at, unsigned value, size_t bytes) {
    for (size_t index = 0; index < bytes; index++) {
        datagram[at + index] = static_cast<char>((value >> (8 * index)) & 0xFF);
    }
}

unsigned get_number(const std::string& datagram, size_t at, size_t bytes) {
    unsigned value = 0;
    for (size_t index = 0; index < bytes; index++) {
        value |= static_cast<unsigned>(static_cast<unsigned char>(datagram[at + index])) << (8 * index);
    }
    return value;
}

std::string random_number() {
    std::random_device source;
    std::string number(8, '\0');
    for (char& byte : number) {
        byte = static_cast<char>(source());
    }
    return number;
}

// One UDP port of an entry while the check runs.
struct Target {
    PortResult* result = nullptr;
    sockaddr_in address{};
    std::string cookie;
    bool hello_sent = false;
    unsigned last_hello = 0;
    unsigned pings_sent = 0;   // when the pings went out
    bool pings_again = false;  // the missing ones were sent once more
    unsigned echoed = 0;       // one bit per ping that came back (small ones, then large ones)
};

class Stopwatch {
  public:
    unsigned milliseconds() const {
        auto passed = std::chrono::steady_clock::now() - start_;
        return static_cast<unsigned>(std::chrono::duration_cast<std::chrono::milliseconds>(passed).count());
    }

  private:
    std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

void send_to(SOCKET udp, const Target& target, const std::string& datagram) {
    sendto(udp, datagram.data(), static_cast<int>(datagram.size()), 0,
           reinterpret_cast<const sockaddr*>(&target.address), sizeof(target.address));
}

// Every ping that has not come back yet (at first: all of them).
void send_pings(SOCKET udp, Target& target, size_t index, const std::string& number, unsigned now,
                const entries::Policy& policy) {
    Packet ping;
    ping.kind = PING;
    ping.milliseconds = now;
    ping.number = number;
    ping.cookie = target.cookie;
    int total = policy.pings + policy.large_pings;
    target.pings_sent = now;
    for (int count = 0; count < total; count++) {
        if (target.echoed & (1u << count)) {
            continue;
        }
        bool large = count >= policy.pings;
        ping.sequence = static_cast<unsigned>(index << 8) | static_cast<unsigned>(count);
        send_to(udp, target, build(ping, large ? static_cast<size_t>(policy.large_bytes) : HEADER_BYTES));
    }
    target.result->pings = policy.pings;
    target.result->large_pings = policy.large_pings;
}

void note_delay(PortResult& result, unsigned sent, unsigned now) {
    double delay = static_cast<double>(now - sent);
    if (result.delay_ms < 0 || delay < result.delay_ms) {
        result.delay_ms = delay;
    }
}

// One datagram of the server: a challenge starts the pings, a pong is counted.
void take_reply(SOCKET udp, std::vector<Target>& targets, const sockaddr_in& from, const std::string& datagram,
                const std::string& number, unsigned now, const entries::Policy& policy) {
    Packet reply;
    if (!parse(datagram, reply) || reply.number != number) {
        return;
    }
    size_t index = reply.sequence >> 8;
    if (index >= targets.size() || targets[index].address.sin_port != from.sin_port ||
        targets[index].address.sin_addr.s_addr != from.sin_addr.s_addr) {
        return;
    }
    Target& target = targets[index];
    if (reply.kind == CHALLENGE && !target.result->answered) {
        target.result->answered = true;
        target.cookie = reply.cookie;
        note_delay(*target.result, reply.milliseconds, now);
        send_pings(udp, target, index, number, now, policy);
    } else if (reply.kind == PONG && target.result->answered) {
        int count = static_cast<int>(reply.sequence & 0xFF);
        if (count >= policy.pings + policy.large_pings || (target.echoed & (1u << count))) {
            return;  // a ping sent twice counts once
        }
        target.echoed |= 1u << count;
        bool large = count >= policy.pings;
        if (large) {
            target.result->large_pongs++;
        } else {
            target.result->pongs++;
            note_delay(*target.result, reply.milliseconds, now);
        }
    }
}

bool all_answers_in(const std::vector<Target>& targets) {
    return std::all_of(targets.begin(), targets.end(), [](const Target& target) {
        const PortResult& result = *target.result;
        return result.answered && result.pongs >= result.pings && result.large_pongs >= result.large_pings;
    });
}

// The name lookup within `wait_ms`, the check's own time: a lookup that hangs is left to end on its own (it holds
// its own Winsock reference) and the entry counts as not resolved.
bool resolve(const std::string& host, unsigned wait_ms, sockaddr_in& address, std::string& text) {
    struct Lookup {
        std::mutex lock;
        std::condition_variable ended;
        bool done = false;
        bool found = false;
        sockaddr_in address{};
    };
    auto lookup = std::make_shared<Lookup>();
    std::thread([lookup, host] {
        WSADATA started{};
        bool winsock = WSAStartup(MAKEWORD(2, 2), &started) == 0;
        addrinfo hints{};
        hints.ai_family = AF_INET;  // the game itself speaks IPv4 only
        hints.ai_socktype = SOCK_DGRAM;
        addrinfo* found = nullptr;
        bool resolved = winsock && getaddrinfo(host.c_str(), nullptr, &hints, &found) == 0 && found;
        sockaddr_in result{};
        if (resolved) {
            result = *reinterpret_cast<sockaddr_in*>(found->ai_addr);
        }
        if (found) {
            freeaddrinfo(found);
        }
        if (winsock) {
            WSACleanup();
        }
        std::lock_guard<std::mutex> guard(lookup->lock);
        lookup->done = true;
        lookup->found = resolved;
        lookup->address = result;
        lookup->ended.notify_all();
    }).detach();
    std::unique_lock<std::mutex> guard(lookup->lock);
    if (!lookup->ended.wait_for(guard, std::chrono::milliseconds(wait_ms), [&] { return lookup->done; }) ||
        !lookup->found) {
        return false;
    }
    address = lookup->address;
    char dotted[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &address.sin_addr, dotted, sizeof(dotted));
    text = dotted;
    return true;
}

void set_nonblocking(SOCKET socket_handle) {
    u_long on = 1;
    ioctlsocket(socket_handle, FIONBIO, &on);
}

SOCKET start_connect(const sockaddr_in& address) {
    SOCKET tcp = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    set_nonblocking(tcp);
    connect(tcp, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    return tcp;
}

bool all_echoed(const Target& target, const entries::Policy& policy) {
    return target.echoed == (1u << (policy.pings + policy.large_pings)) - 1;
}

void probe_entry(EntryResult& result, const entries::Policy& policy) {
    Stopwatch watch;  // the name lookup counts against the check's time too
    sockaddr_in host{};
    if (!resolve(result.entry.host, static_cast<unsigned>(policy.timeout_ms), host, result.address)) {
        return;
    }
    std::string number = random_number();
    SOCKET udp = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    set_nonblocking(udp);
    sockaddr_in login = host;
    login.sin_port = htons(static_cast<u_short>(result.entry.login));
    // the sign-in port: a connect that failed, or still has no answer at half the time, gets a second one beside it
    std::vector<SOCKET> connects{start_connect(login)};
    bool tried_twice = false;

    std::vector<Target> targets;
    std::vector<PortResult*> ports{&result.lobby};
    for (PortResult& match : result.match) {
        ports.push_back(&match);
    }
    for (PortResult* port : ports) {
        Target target;
        target.result = port;
        target.address = host;
        target.address.sin_port = htons(static_cast<u_short>(port->port));
        targets.push_back(target);
    }

    while (watch.milliseconds() < static_cast<unsigned>(policy.timeout_ms)) {
        unsigned now = watch.milliseconds();
        for (size_t index = 0; index < targets.size(); index++) {
            Target& target = targets[index];
            bool due = !target.hello_sent || now - target.last_hello >= HELLO_EVERY_MS;
            if (!target.result->answered && due) {
                Packet hello;
                hello.kind = HELLO;
                hello.sequence = static_cast<unsigned>(index << 8);
                hello.milliseconds = now;
                hello.number = number;
                send_to(udp, target, build(hello));
                target.hello_sent = true;
                target.last_hello = now;
            }
            if (target.result->answered && !target.pings_again && now - target.pings_sent >= PING_AGAIN_MS &&
                !all_echoed(target, policy)) {
                send_pings(udp, target, index, number, now, policy);
                target.pings_again = true;
            }
        }
        bool first_over = connects.empty() || now >= static_cast<unsigned>(policy.timeout_ms) / 2;
        if (!result.login && !tried_twice && first_over) {
            connects.push_back(start_connect(login));
            tried_twice = true;
        }
        fd_set readable;
        fd_set writable;
        fd_set failed;
        FD_ZERO(&readable);
        FD_ZERO(&writable);
        FD_ZERO(&failed);
        FD_SET(udp, &readable);
        for (SOCKET tcp : connects) {
            FD_SET(tcp, &writable);
            FD_SET(tcp, &failed);
        }
        timeval slice{0, static_cast<long>(WAIT_SLICE_MS) * 1000};
        select(0, &readable, &writable, &failed, &slice);
        for (auto tcp = connects.begin(); tcp != connects.end();) {
            if (FD_ISSET(*tcp, &writable) || FD_ISSET(*tcp, &failed)) {
                result.login = result.login || FD_ISSET(*tcp, &writable) != 0;
                closesocket(*tcp);
                tcp = connects.erase(tcp);
            } else {
                ++tcp;
            }
        }
        char buffer[2048];
        sockaddr_in from{};
        int from_size = sizeof(from);
        int received = recvfrom(udp, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&from), &from_size);
        while (received > 0) {
            take_reply(udp, targets, from, std::string(buffer, static_cast<size_t>(received)), number,
                       watch.milliseconds(), policy);
            from_size = sizeof(from);
            received = recvfrom(udp, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&from), &from_size);
        }
        bool sign_in_known = result.login || (tried_twice && connects.empty());
        if (sign_in_known && all_answers_in(targets)) {
            break;
        }
    }
    for (SOCKET tcp : connects) {
        closesocket(tcp);
    }
    closesocket(udp);
}

const PortResult* first_unanswered(const EntryResult& result) {
    for (const PortResult& match : result.match) {
        if (!match.answered) {
            return &match;
        }
    }
    return nullptr;
}

bool large_ok(const PortResult& port) {
    return port.large_pings == 0 || port.large_pongs > 0;
}

int answering(const EntryResult& result) {
    int count = (result.login ? 1 : 0) + (result.lobby.answered ? 1 : 0);
    for (const PortResult& match : result.match) {
        count += match.answered ? 1 : 0;
    }
    return count;
}

std::string port_line(const char* name, const PortResult& port) {
    char line[200];
    if (!port.answered) {
        snprintf(line, sizeof(line), "  %-6s UDP %-5d no answer\r\n", name, port.port);
    } else {
        snprintf(line, sizeof(line), "  %-6s UDP %-5d answers: %d of %d pings, %d of %d large, %.0f ms\r\n", name,
                 port.port, port.pongs, port.pings, port.large_pongs, port.large_pings, port.delay_ms);
    }
    return line;
}

}  // namespace

std::string build(const Packet& packet, size_t total_bytes) {
    std::string datagram((std::min)((std::max)(total_bytes, HEADER_BYTES), LONGEST_BYTES), '\0');
    memcpy(&datagram[0], MAGIC, MAGIC_BYTES);
    datagram[MAGIC_BYTES] = static_cast<char>(VERSION);
    datagram[MAGIC_BYTES + 1] = static_cast<char>(packet.kind);
    put_number(datagram, SEQUENCE_AT, packet.sequence, 2);
    put_number(datagram, MILLISECONDS_AT, packet.milliseconds, 4);
    datagram.replace(NUMBER_AT, (std::min)(packet.number.size(), size_t{8}), packet.number, 0, 8);
    datagram.replace(COOKIE_AT, (std::min)(packet.cookie.size(), size_t{8}), packet.cookie, 0, 8);
    return datagram;
}

bool parse(const std::string& datagram, Packet& packet) {
    if (datagram.size() < HEADER_BYTES || datagram.size() > LONGEST_BYTES ||
        memcmp(datagram.data(), MAGIC, MAGIC_BYTES) != 0 || static_cast<unsigned char>(datagram[MAGIC_BYTES]) != VERSION) {
        return false;
    }
    packet.kind = static_cast<unsigned char>(datagram[MAGIC_BYTES + 1]);
    packet.sequence = get_number(datagram, SEQUENCE_AT, 2);
    packet.milliseconds = get_number(datagram, MILLISECONDS_AT, 4);
    packet.number = datagram.substr(NUMBER_AT, 8);
    packet.cookie = datagram.substr(COOKIE_AT, 8);
    return true;
}

bool wanted(const std::vector<entries::Entry>& list, bool server_has_probe, bool custom_server) {
    return !list.empty() && server_has_probe && !custom_server;
}

Report check(const std::vector<entries::Entry>& list, const entries::Policy& policy) {
    Report report;
    WSADATA started{};
    if (WSAStartup(MAKEWORD(2, 2), &started) != 0) {
        return report;
    }
    for (const entries::Entry& entry : list) {
        EntryResult result;
        result.entry = entry;
        result.lobby.port = entry.lobby;
        for (int port : entry.match) {
            PortResult match;
            match.port = port;
            result.match.push_back(match);
        }
        report.entries.push_back(result);
    }
    std::vector<std::thread> workers;
    for (EntryResult& result : report.entries) {
        workers.emplace_back([&result, &policy] { probe_entry(result, policy); });
    }
    for (std::thread& worker : workers) {
        worker.join();
    }
    WSACleanup();
    report.when = static_cast<long long>(time(nullptr));
    return report;
}

bool usable(const EntryResult& result) {
    bool ports = result.login && result.lobby.answered && large_ok(result.lobby) && !first_unanswered(result);
    return ports && std::all_of(result.match.begin(), result.match.end(), large_ok);
}

int loss_percent(const EntryResult& result) {
    int sent = result.lobby.pings;
    int received = result.lobby.pongs;
    for (const PortResult& match : result.match) {
        sent += match.pings;
        received += match.pongs;
    }
    return sent > 0 ? 100 - 100 * (std::min)(received, sent) / sent : 100;
}

double delay_ms(const EntryResult& result) {
    double slowest = result.lobby.delay_ms;
    for (const PortResult& match : result.match) {
        slowest = (std::max)(slowest, match.delay_ms);
    }
    return slowest;
}

namespace {

bool named(const std::vector<std::string>& names, const std::string& name) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

// The best usable entry: the list's first, unless a later one has less loss or, at equal loss, less delay.
int best_usable(const Report& report, const entries::Policy& policy, const std::vector<std::string>& left_out) {
    int best = -1;
    for (int index = 0; index < static_cast<int>(report.entries.size()); index++) {
        const EntryResult& candidate = report.entries[index];
        if (!usable(candidate) || named(left_out, candidate.entry.name)) {
            continue;
        }
        if (best < 0) {
            best = index;
            continue;
        }
        const EntryResult& leader = report.entries[best];
        int less_loss = loss_percent(leader) - loss_percent(candidate);
        double less_delay = delay_ms(leader) - delay_ms(candidate);
        bool loss_wins = less_loss >= policy.loss_step;
        bool loss_equal = less_loss > -policy.loss_step && !loss_wins;
        // a later entry wins only by a whole step: measurement noise never moves a player between entries
        if (loss_wins || (loss_equal && less_delay >= policy.delay_step_ms)) {
            best = index;
        }
    }
    return best;
}

}  // namespace

int choose(const Report& report, const entries::Policy& policy, const std::string& fixed,
           const std::vector<std::string>& in_trouble) {
    int count = static_cast<int>(report.entries.size());
    for (int index = 0; index < count; index++) {
        if (!fixed.empty() && report.entries[index].entry.name == fixed) {
            return index;
        }
    }
    int best = best_usable(report, policy, in_trouble);
    if (best < 0) {
        best = best_usable(report, policy, {});
    }
    if (best >= 0) {
        return best;
    }
    for (int index = 0; index < count; index++) {
        if (best < 0 || answering(report.entries[index]) > answering(report.entries[best])) {
            best = index;
        }
    }
    return best;
}

bool all_in_trouble(const Report& report, const std::vector<std::string>& in_trouble) {
    bool any_usable = false;
    for (const EntryResult& result : report.entries) {
        if (usable(result) && !named(in_trouble, result.entry.name)) {
            return false;
        }
        any_usable = any_usable || usable(result);
    }
    return any_usable;
}

std::string to_text(const Trouble& trouble) {
    if (trouble.entries.empty()) {
        return "";
    }
    std::string names;
    for (const std::string& name : trouble.entries) {
        names += (names.empty() ? "" : ",") + name;
    }
    return trouble.network + "|" + names + "|" + std::to_string(trouble.when);
}

Trouble trouble_from(const std::string& text) {
    Trouble trouble;
    size_t first = text.find('|');
    size_t second = first == std::string::npos ? first : text.find('|', first + 1);
    if (second == std::string::npos) {
        return trouble;
    }
    std::string names = text.substr(first + 1, second - first - 1);
    size_t at = 0;
    while (at <= names.size()) {
        size_t comma = names.find(',', at);
        std::string name = names.substr(at, comma == std::string::npos ? std::string::npos : comma - at);
        if (!entries::valid_name(name)) {
            return Trouble();
        }
        trouble.entries.push_back(name);
        at = comma == std::string::npos ? names.size() + 1 : comma + 1;
    }
    trouble.network = text.substr(0, first);
    trouble.when = strtoll(text.c_str() + second + 1, nullptr, 10);
    return trouble;
}

Trouble current_trouble(const Trouble& trouble, const entries::Policy& policy, long long now, const std::string& network) {
    bool counts = trouble.network == network && now - trouble.when < policy.retry_days * 86400LL;
    return counts ? trouble : Trouble();
}

bool note_start(Trouble& trouble, const std::string& entry, bool passed, bool signed_in, bool lobby_opened,
                long long now, const std::string& network) {
    if (entry.empty()) {
        return false;
    }
    if (lobby_opened) {  // it works: whatever was noted about it is over
        trouble.entries.erase(std::remove(trouble.entries.begin(), trouble.entries.end(), entry), trouble.entries.end());
        return false;
    }
    // a start that never signed in (closed at the sign-in screen, a wrong password) says nothing about the lobby
    if (!passed || !signed_in) {
        return false;
    }
    if (trouble.network != network) {
        trouble = Trouble();
        trouble.network = network;
    }
    if (!named(trouble.entries, entry)) {
        trouble.entries.push_back(entry);
    }
    trouble.when = now;
    return true;
}

bool log_signed_in(const std::string& game_log) {
    return game_log.find("sign in success.") != std::string::npos;
}

bool log_lobby_opened(const std::string& game_log) {
    return game_log.find("connection_successful:") != std::string::npos;
}

std::string problem(const Report& report, int chosen, bool site_answered) {
    if (chosen < 0 || chosen >= static_cast<int>(report.entries.size())) {
        return "";
    }
    const EntryResult& result = report.entries[chosen];
    if (usable(result)) {
        return "";
    }
    bool anything = std::any_of(report.entries.begin(), report.entries.end(), [](const EntryResult& entry) {
        return answering(entry) > 0;
    });
    if (!anything) {
        return site_answered ? "none" : "down";
    }
    return entry_problem(result);
}

std::string entry_problem(const EntryResult& result) {
    if (usable(result)) {
        return "";
    }
    if (!result.login) {
        return "tcp";
    }
    if (!result.lobby.answered) {
        return "lobby";
    }
    if (first_unanswered(result)) {
        return "match";
    }
    return "large";
}

std::string blocked_ports(const EntryResult& result, const std::string& problem_code) {
    if (problem_code == "tcp") {
        return "TCP " + std::to_string(result.entry.login);
    }
    if (problem_code == "lobby") {
        return "UDP " + std::to_string(result.lobby.port);
    }
    std::string ports;
    if (problem_code == "match") {
        for (const PortResult& match : result.match) {
            if (!match.answered) {
                ports += (ports.empty() ? "UDP " : ", ") + std::to_string(match.port);
            }
        }
    }
    if (problem_code == "none" || problem_code == "down") {
        ports = "TCP " + std::to_string(result.entry.login) + ", UDP " + std::to_string(result.lobby.port);
        for (const PortResult& match : result.match) {
            ports += ", " + std::to_string(match.port);
        }
    }
    return ports;
}

std::string table(const Report& report, int chosen) {
    std::string text;
    for (int index = 0; index < static_cast<int>(report.entries.size()); index++) {
        const EntryResult& result = report.entries[index];
        text += "entry " + result.entry.name + " (" + result.entry.host + (result.address.empty() ? ", not resolved" : "") +
                ")" + (index == chosen ? " <- chosen" : "") + (usable(result) ? "" : " NOT usable") + "\r\n";
        text += "  sign-in TCP " + std::to_string(result.entry.login) + (result.login ? " connects" : " no connection") +
                "\r\n";
        text += port_line("lobby", result.lobby);
        for (const PortResult& match : result.match) {
            text += port_line("match", match);
        }
    }
    return text;
}

std::string to_json(const Report& report, int chosen, bool site_answered) {
    if (chosen < 0 || chosen >= static_cast<int>(report.entries.size())) {
        return "{\"known\":false}";
    }
    const EntryResult& result = report.entries[chosen];
    std::string code = problem(report, chosen, site_answered);
    // the entries the game does not go through and what is blocked on each: said in Settings, not as a warning
    std::string others;
    for (int index = 0; index < static_cast<int>(report.entries.size()); index++) {
        const EntryResult& other = report.entries[index];
        std::string ports = blocked_ports(other, entry_problem(other));
        if (index != chosen && !ports.empty()) {
            others += (others.empty() ? "" : ",") + ("{\"entry\":" + json::quote(other.entry.name) + ",\"ports\":" +
                                                     json::quote(ports) + "}");
        }
    }
    return "{\"known\":true,\"entry\":" + json::quote(result.entry.name) + ",\"problem\":" + json::quote(code) +
           ",\"ports\":" + json::quote(blocked_ports(result, code)) +
           ",\"loss\":" + std::to_string(loss_percent(result)) +
           ",\"delay\":" + std::to_string(static_cast<int>(delay_ms(result))) +
           ",\"when\":" + std::to_string(report.when) + ",\"others\":[" + others + "]}";
}

std::string summary(const Report& report, int chosen) {
    std::string text;
    for (int index = 0; index < static_cast<int>(report.entries.size()); index++) {
        const EntryResult& result = report.entries[index];
        text += (text.empty() ? "" : "; ") + result.entry.name + (usable(result) ? " usable" : " NOT usable") + " (" +
                std::to_string(loss_percent(result)) + " % loss, " +
                std::to_string(static_cast<int>(delay_ms(result))) + " ms)" + (index == chosen ? " <- chosen" : "");
    }
    return text;
}

bool fresh(const Report& report, const entries::Policy& policy, long long now, const std::string& network) {
    return report.when > 0 && now - report.when < policy.valid_minutes * 60LL && report.network == network;
}

}  // namespace reach
