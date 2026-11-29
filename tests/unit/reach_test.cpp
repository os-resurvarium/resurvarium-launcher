// The connection check (src/app/reach.h, entries.h) against stand-in servers on loopback: no network, no game.
#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../../src/app/entries.h"
#include "../../src/app/patches.h"
#include "../../src/app/reach.h"

namespace {

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += ok ? 0 : 1;
}

int bound_port(SOCKET socket_handle) {
    sockaddr_in address{};
    int size = sizeof(address);
    getsockname(socket_handle, reinterpret_cast<sockaddr*>(&address), &size);
    return ntohs(address.sin_port);
}

SOCKET bind_loopback(int type) {
    SOCKET socket_handle = socket(AF_INET, type, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(socket_handle, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
    return socket_handle;
}

// A game port as the server answers it: a challenge for a hello, an echo for a ping that returns the cookie.
class Port {
  public:
    // drops_first: the first copy of every ping is lost on the way, as a burst on a real line can lose them
    explicit Port(bool answers = true, bool drops_large = false, bool drops_first = false)
        : drops_large_(drops_large), drops_first_(drops_first) {
        socket_ = bind_loopback(SOCK_DGRAM);
        port_ = bound_port(socket_);
        if (answers) {
            thread_ = std::thread([this] { serve(); });
        }
    }

    ~Port() {
        stop_ = true;
        closesocket(socket_);
        if (thread_.joinable()) {
            thread_.join();
        }
    }

    int port() const { return port_; }

  private:
    void serve() {
        const std::string cookie = "COOKIE!!";
        char buffer[2048];
        while (!stop_) {
            sockaddr_in from{};
            int from_size = sizeof(from);
            int received = recvfrom(socket_, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr*>(&from), &from_size);
            if (received <= 0) {
                break;
            }
            std::string datagram(buffer, static_cast<size_t>(received));
            reach::Packet packet;
            if (!reach::parse(datagram, packet)) {
                continue;
            }
            std::string reply;
            if (packet.kind == reach::HELLO) {
                packet.kind = reach::CHALLENGE;
                packet.cookie = cookie;
                reply = reach::build(packet);
            } else if (packet.kind == reach::PING && packet.cookie == cookie) {
                bool large = datagram.size() > reach::HEADER_BYTES;
                if ((large && drops_large_) || (drops_first_ && seen_.insert(packet.sequence).second)) {
                    continue;
                }
                reply = datagram;
                reply[9] = static_cast<char>(reach::PONG);
            }
            if (!reply.empty()) {
                sendto(socket_, reply.data(), static_cast<int>(reply.size()), 0, reinterpret_cast<const sockaddr*>(&from),
                       from_size);
            }
        }
    }

    SOCKET socket_ = INVALID_SOCKET;
    int port_ = 0;
    bool drops_large_ = false;
    bool drops_first_ = false;
    std::set<unsigned> seen_;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

// A sign-in port: it only has to take the connection.
class SignIn {
  public:
    SignIn() {
        socket_ = bind_loopback(SOCK_STREAM);
        listen(socket_, 8);
        port_ = bound_port(socket_);
    }

    ~SignIn() { closesocket(socket_); }

    int port() const { return port_; }

  private:
    SOCKET socket_ = INVALID_SOCKET;
    int port_ = 0;
};

// A port number nothing listens on: bound once, then closed.
int closed_tcp_port() {
    SOCKET socket_handle = bind_loopback(SOCK_STREAM);
    int port = bound_port(socket_handle);
    closesocket(socket_handle);
    return port;
}

entries::Entry entry_of(const std::string& name, int login, int lobby, std::vector<int> match) {
    entries::Entry entry;
    entry.name = name;
    entry.host = "127.0.0.1";
    entry.login = login;
    entry.lobby = lobby;
    entry.match = std::move(match);
    return entry;
}

entries::Policy quick_policy() {
    entries::Policy policy;
    policy.timeout_ms = 700;
    return policy;
}

void test_packets() {
    reach::Packet packet;
    packet.kind = reach::PING;
    packet.sequence = 0x0203;
    packet.milliseconds = 123456;
    packet.number = "12345678";
    packet.cookie = "abcdefgh";
    std::string datagram = reach::build(packet, 1200);
    reach::Packet read;
    expect(datagram.size() == 1200 && reach::parse(datagram, read) && read.kind == reach::PING &&
               read.sequence == 0x0203 && read.milliseconds == 123456 && read.number == "12345678" &&
               read.cookie == "abcdefgh",
           "a packet is read back as it was built, padding included");
    expect(reach::build(packet).size() == reach::HEADER_BYTES && reach::build(packet, 5000).size() == 1232,
           "a packet is never shorter than its header nor longer than the server answers");
    std::string other_version = datagram;
    other_version[8] = 2;
    expect(!reach::parse("RSVREACH", read) && !reach::parse(std::string(40, 'x'), read) &&
               !reach::parse(other_version, read),
           "a short datagram, another protocol's and another version's are refused");
}

void test_entries() {
    std::string body =
        "{\"format\":1,\"sequence\":7,\"packages\":[{\"id\":\"one\",\"version\":2,\"size\":10,\"sha256\":\"" +
        std::string(64, 'a') +
        "\",\"url\":\"https://example.org/patches/one-2.db\"}],"
        "\"entries\":[{\"name\":\"main\",\"host\":\"play.example.org\",\"login\":65000,\"lobby\":65001,"
        "\"match\":[65002,65004]},"
        "{\"name\":\"low\",\"host\":\"play.example.org\",\"login\":27015,\"lobby\":27016,\"match\":[27017,27019]},"
        "{\"name\":\"low\",\"host\":\"twice.example.org\",\"login\":1,\"lobby\":2,\"match\":[3]},"
        "{\"name\":\"Bad Name\",\"host\":\"play.example.org\",\"login\":1,\"lobby\":2,\"match\":[3]},"
        "{\"name\":\"noport\",\"host\":\"play.example.org\",\"login\":0,\"lobby\":2,\"match\":[3]},"
        "{\"name\":\"nomatch\",\"host\":\"play.example.org\",\"login\":1,\"lobby\":2,\"match\":[]},"
        "{\"name\":\"badhost\",\"host\":\"play.example.org -evil\",\"login\":1,\"lobby\":2,\"match\":[3]},"
        "{\"name\":\"high\",\"host\":\"play.example.org\",\"login\":1,\"lobby\":2,\"match\":[70000]}],"
        "\"check\":{\"timeout_ms\":900,\"pings\":99,\"valid_minutes\":30}}";
    std::vector<entries::Entry> list = entries::listed(body);
    expect(list.size() == 2 && list[0].name == "main" && list[0].host == "play.example.org" && list[0].login == 65000 &&
               list[0].lobby == 65001 && list[0].match == std::vector<int>({65002, 65004}) && list[1].name == "low",
           "the release's entries in their order");
    expect(entries::server_of(list[1]) == "play.example.org:27015", "an entry's sign-in address as the game takes it");
    entries::Policy policy = entries::policy(body);
    entries::Policy defaults;
    expect(policy.timeout_ms == 900 && policy.valid_minutes == 30 && policy.pings == defaults.pings &&
               policy.large_bytes == defaults.large_bytes,
           "check values within their range are taken, one outside it and a missing one keep the default");
    expect(entries::listed("{\"format\":1,\"packages\":[]}").empty() && entries::listed("").empty(),
           "a release without entries has none");
    expect(patches::listed(body).size() == 1 && patches::listed(body)[0].id == "one",
           "the packages are still read when entries follow them");
}

void test_all_ports_answer() {
    SignIn sign_in;
    Port lobby;
    Port first_match;
    Port second_match;
    entries::Policy policy = quick_policy();
    auto started = std::chrono::steady_clock::now();
    reach::Report report = reach::check(
        {entry_of("main", sign_in.port(), lobby.port(), {first_match.port(), second_match.port()})}, policy);
    auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    const reach::EntryResult& result = report.entries[0];
    expect(result.login && result.lobby.answered && result.match[0].answered && result.match[1].answered,
           "sign-in, lobby and both match ports answer");
    expect(result.lobby.pongs == policy.pings && result.match[1].large_pongs == policy.large_pings &&
               reach::loss_percent(result) == 0 && reach::delay_ms(result) >= 0,
           "every small and large ping comes back");
    expect(reach::usable(result) && reach::choose(report, policy, "") == 0 && reach::problem(report, 0, true).empty(),
           "the entry is usable and chosen");
    expect(took.count() < policy.timeout_ms, "the check ends when every answer is in, before its timeout");
    expect(report.when > 0, "the report carries its time");
}

void test_blocked_cases() {
    SignIn sign_in;
    Port lobby;
    Port match;
    Port silent_match(false);
    Port silent_lobby(false);
    Port small_only(true, true);
    entries::Policy policy = quick_policy();

    reach::Report one_silent = reach::check(
        {entry_of("main", sign_in.port(), lobby.port(), {match.port(), silent_match.port()})}, policy);
    expect(!reach::usable(one_silent.entries[0]) && reach::problem(one_silent, 0, true) == "match" &&
               reach::blocked_ports(one_silent.entries[0], "match") == "UDP " + std::to_string(silent_match.port()),
           "a silent match port is named");

    reach::Report no_lobby = reach::check({entry_of("main", sign_in.port(), silent_lobby.port(), {match.port()})}, policy);
    expect(reach::problem(no_lobby, 0, true) == "lobby" &&
               reach::blocked_ports(no_lobby.entries[0], "lobby") == "UDP " + std::to_string(silent_lobby.port()),
           "a silent lobby port is named");

    int closed = closed_tcp_port();
    reach::Report no_sign_in = reach::check({entry_of("main", closed, lobby.port(), {match.port()})}, policy);
    expect(!no_sign_in.entries[0].login && reach::problem(no_sign_in, 0, true) == "tcp" &&
               reach::blocked_ports(no_sign_in.entries[0], "tcp") == "TCP " + std::to_string(closed),
           "a sign-in port that takes no connection is named");

    reach::Report large_lost = reach::check({entry_of("main", sign_in.port(), small_only.port(), {match.port()})}, policy);
    expect(large_lost.entries[0].lobby.pongs == policy.pings && large_lost.entries[0].lobby.large_pongs == 0 &&
               !reach::usable(large_lost.entries[0]) && reach::problem(large_lost, 0, true) == "large",
           "small pings pass and large ones do not: its own problem");

    reach::Report nothing = reach::check({entry_of("main", closed, silent_lobby.port(), {silent_match.port()})}, policy);
    expect(reach::problem(nothing, 0, true) == "none" && reach::problem(nothing, 0, false) == "down",
           "nothing answers: blocked here when the website answered, down when it did not either");

    reach::Report two = reach::check({entry_of("main", sign_in.port(), silent_lobby.port(), {match.port()}),
                                      entry_of("low", sign_in.port(), lobby.port(), {match.port()})},
                                     policy);
    expect(reach::choose(two, policy, "") == 1 && reach::problem(two, 1, true).empty(),
           "the second entry is chosen when the first is blocked");
    expect(reach::choose(two, policy, "main") == 0 && reach::problem(two, 0, true) == "lobby",
           "a fixed entry is kept and its problem shown");
    expect(reach::choose(two, policy, "gone") == 1, "a fixed entry the list no longer has: the choice is automatic");
    std::string text = reach::table(two, 1);
    expect(text.find("entry low") != std::string::npos && text.find("<- chosen") != std::string::npos &&
               text.find("no answer") != std::string::npos,
           "the table for the log names every entry, the chosen one and a silent port");
    std::string page = reach::to_json(two, 1, true);
    expect(page.find("\"entry\":\"low\"") != std::string::npos && page.find("\"problem\":\"\"") != std::string::npos &&
               reach::to_json(reach::Report(), -1, true) == "{\"known\":false}",
           "the page gets the chosen entry, or that no check ran");
    std::string blocked = "\"others\":[{\"entry\":\"main\",\"ports\":\"UDP " + std::to_string(silent_lobby.port()) + "\"}]";
    expect(page.find(blocked) != std::string::npos && reach::entry_problem(two.entries[0]) == "lobby" &&
               reach::entry_problem(two.entries[1]).empty(),
           "and the other entry with the port that is blocked on it");
    expect(reach::summary(two, 1).find("main NOT usable") != std::string::npos &&
               reach::summary(two, 1).find("low usable") != std::string::npos,
           "the log's line names every entry's verdict");
}

reach::EntryResult measured(const std::string& name, int pongs, double delay) {
    reach::EntryResult result;
    result.entry = entry_of(name, 1, 2, {3});
    result.login = true;
    for (reach::PortResult* port : {&result.lobby}) {
        port->answered = true;
        port->pings = 4;
        port->pongs = pongs;
        port->delay_ms = delay;
    }
    reach::PortResult match = result.lobby;
    result.match.push_back(match);
    return result;
}

// One lost copy of a ping is not a blocked port: each ping missing after a moment is sent once more in the same check,
// and counts as lost only when that copy is lost too. (1.3.0's first candidate showed an entry "NOT usable" at 0 %
// loss once: both large pings of one port lost, or the sign-in connect, decide alone.)
void test_a_lost_ping_is_sent_again() {
    SignIn sign_in;
    Port lobby(true, false, true);
    Port match(true, false, true);
    entries::Policy policy = quick_policy();
    reach::Report report = reach::check({entry_of("main", sign_in.port(), lobby.port(), {match.port()})}, policy);
    const reach::EntryResult& result = report.entries[0];
    expect(result.lobby.pongs == policy.pings && result.lobby.large_pongs == policy.large_pings &&
               result.match[0].pongs == policy.pings && result.match[0].large_pongs == policy.large_pings,
           "every ping whose first copy was lost comes back on its second, counted once");
    expect(reach::usable(result) && reach::loss_percent(result) == 0, "the entry is usable at 0 % loss");
    Port small_only(true, true, true);
    reach::Report lost_twice = reach::check({entry_of("main", sign_in.port(), small_only.port(), {match.port()})}, policy);
    expect(!reach::usable(lost_twice.entries[0]) && lost_twice.entries[0].lobby.large_pongs == 0 &&
               lost_twice.entries[0].lobby.pongs == policy.pings,
           "a ping lost on both tries still counts: large pings that never pass make the entry unusable");
}

// The check's time covers the name lookup: an entry whose host does not resolve ends within the timeout.
void test_the_lookup_counts_against_the_time() {
    entries::Policy policy = quick_policy();
    entries::Entry entry = entry_of("main", 1, 2, {3});
    entry.host = "no-such-host.invalid";
    auto started = std::chrono::steady_clock::now();
    reach::Report report = reach::check({entry}, policy);
    auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    expect(report.entries[0].address.empty() && !reach::usable(report.entries[0]) &&
               took.count() < policy.timeout_ms + 500,
           "a host that does not resolve: not usable, within the check's time");
}

void test_choice() {
    entries::Policy policy;
    reach::Report report;
    report.entries = {measured("main", 4, 55), measured("low", 4, 31)};
    expect(reach::choose(report, policy, "") == 0, "a delay less than a step lower: the list's order stands");
    report.entries = {measured("main", 4, 130), measured("relay", 4, 31)};
    expect(reach::choose(report, policy, "") == 1, "a delay more than a step lower wins");
    report.entries = {measured("main", 2, 20), measured("low", 4, 90)};
    expect(reach::choose(report, policy, "") == 1, "less loss wins over less delay");
    report.entries = {measured("main", 3, 20), measured("low", 3, 20)};
    expect(reach::choose(report, policy, "") == 0, "equal loss and delay: the first entry");
    expect(reach::choose(reach::Report(), policy, "") == -1 && reach::problem(reach::Report(), -1, true).empty(),
           "an empty report chooses nothing and names no problem");
    report.when = 1000;
    report.network = "home";
    expect(reach::fresh(report, policy, 1000 + 599, "home") && !reach::fresh(report, policy, 1000 + 600, "home") &&
               !reach::fresh(report, policy, 1001, "cafe") && !reach::fresh(reach::Report(), policy, 1, ""),
           "a result is fresh for the policy's minutes on the network it was made on");
}

// The three states a release can be met in (docs/release.md): each decides the way in without the window.
void test_start_choice() {
    std::vector<entries::Entry> list = {entry_of("main", 65000, 65001, {65002}), entry_of("low", 27015, 27016, {27017})};
    list[0].host = "play.example.org";
    list[1].host = "play.example.org";
    entries::Choice automatic;
    automatic.server = "play.example.org:65000";
    automatic.default_server = "play.example.org:65000";
    expect(entries::start_entry(automatic, {}, "").empty() &&
               entries::start_server(automatic, {}, "") == "play.example.org:65000" && !reach::wanted({}, true, false),
           "a release without entries: nothing is measured, the game starts with the build's server as 1.2.1 did");
    expect(!reach::wanted(list, false, false) && entries::start_entry(automatic, list, "") == "main" &&
               entries::start_server(automatic, list, "") == "play.example.org:65000",
           "entries against a server without the probe: nothing is measured, the start goes through the first entry");
    expect(reach::wanted(list, true, false) && entries::start_server(automatic, list, "low") == "play.example.org:27015",
           "entries and the probe: the start goes through the entry the check chose");
    entries::Choice other_default = automatic;
    other_default.server = "old.example.org:65000";
    other_default.default_server = "old.example.org:65000";
    expect(entries::start_server(other_default, list, "") == "play.example.org:65000",
           "the release's first entry stands before the build's own server");
    entries::Choice by_line = automatic;
    by_line.server = "play.example.org:27015";
    expect(entries::fixed_entry(by_line, list) == "low" && !entries::custom_server(by_line, list) &&
               entries::start_server(by_line, list, "") == "play.example.org:27015",
           "a server line that names an entry's sign-in is that entry, fixed");
    entries::Choice by_name = automatic;
    by_name.entry = "low";
    expect(entries::fixed_entry(by_name, list) == "low" && entries::start_entry(by_name, list, "") == "low",
           "an entry fixed in Settings is the way in, measured or not");
    by_name.entry = "gone";
    expect(entries::fixed_entry(by_name, list).empty() && entries::start_entry(by_name, list, "") == "main",
           "a fixed entry the list no longer has: automatic again");
    entries::Choice own = automatic;
    own.server = "my.example.net:65000";
    expect(entries::custom_server(own, list) && !reach::wanted(list, true, true) &&
               entries::start_entry(own, list, "main").empty() &&
               entries::start_server(own, list, "main") == "my.example.net:65000",
           "someone's own server is used as it is: no entry, no measurement");
}

void test_trouble() {
    entries::Policy policy;
    reach::Report report;
    report.entries = {measured("main", 4, 20), measured("low", 4, 20)};
    reach::Trouble trouble;
    expect(!reach::note_start(trouble, "main", true, false, false, 100, "home") && trouble.entries.empty(),
           "a start that never signed in says nothing about the lobby");
    expect(!reach::note_start(trouble, "main", false, true, false, 100, "home") && trouble.entries.empty(),
           "an entry the check had not passed is not noted: its problem was already shown");
    expect(reach::note_start(trouble, "main", true, true, false, 100, "home") && trouble.entries.size() == 1,
           "signed in, the check had passed, no lobby: the entry is in trouble");
    expect(reach::choose(report, policy, "", trouble.entries) == 1, "the next start goes through the other entry");
    expect(reach::choose(report, policy, "main", trouble.entries) == 0, "a fixed entry is never switched");
    expect(!reach::all_in_trouble(report, trouble.entries), "one entry is left to try");
    reach::note_start(trouble, "low", true, true, false, 200, "home");
    expect(reach::all_in_trouble(report, trouble.entries) && reach::choose(report, policy, "", trouble.entries) == 0,
           "every usable entry failed once: the list's first again, and the caller empties the list");
    reach::Trouble read = reach::trouble_from(reach::to_text(trouble));
    expect(read.network == "home" && read.entries == trouble.entries && read.when == 200,
           "the trouble list is read back from launcher.cfg as it was written");
    expect(reach::trouble_from("").entries.empty() && reach::trouble_from("home|Bad Name|5").entries.empty() &&
               reach::trouble_from("no bars").entries.empty() && reach::to_text(reach::Trouble()).empty(),
           "nothing and anything malformed read as no trouble");
    expect(reach::current_trouble(trouble, policy, 200 + 6 * 86400, "home").entries.size() == 2 &&
               reach::current_trouble(trouble, policy, 200 + 7 * 86400, "home").entries.empty() &&
               reach::current_trouble(trouble, policy, 300, "cafe").entries.empty(),
           "trouble counts on its network until the policy's retry days have passed");
    reach::note_start(trouble, "low", true, true, true, 300, "home");
    expect(trouble.entries == std::vector<std::string>({"main"}), "a start whose lobby opened takes its entry off the list");
    reach::note_start(trouble, "low", true, true, false, 400, "cafe");
    expect(trouble.network == "cafe" && trouble.entries == std::vector<std::string>({"low"}),
           "trouble on another network starts a new list");
    expect(reach::log_signed_in("login <info>\t[22:51:39.744]\tsign in success.\n") && !reach::log_signed_in("") &&
               reach::log_lobby_opened("lobby <info>\t[22:51:42.196]\tconnection_successful: 1121 svmask 1\n") &&
               !reach::log_lobby_opened("game <info>\tLOBBY: try reconnect\n"),
           "the game's own log lines for a taken sign-in and an open lobby");
}

}  // namespace

int main() {
    WSADATA started{};
    if (WSAStartup(MAKEWORD(2, 2), &started) != 0) {
        std::printf("FAIL Windows gave no sockets\n");
        return 1;
    }
    test_packets();
    test_entries();
    test_all_ports_answer();
    test_blocked_cases();
    test_a_lost_ping_is_sent_again();
    test_the_lookup_counts_against_the_time();
    test_choice();
    test_start_choice();
    test_trouble();
    WSACleanup();
    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
