// The connection check: which of the release's entries this PC reaches, measured on the game's own ports before the
// game starts (a TCP connect to the sign-in port, the server's probe on the lobby and match UDP ports).
#pragma once
#include <string>
#include <vector>

#include "entries.h"

namespace reach {

// The probe datagram (the server's rules: a reply is never longer than its request, echoes need its cookie).
constexpr size_t HEADER_BYTES = 32;
constexpr unsigned char HELLO = 1;
constexpr unsigned char CHALLENGE = 2;
constexpr unsigned char PING = 3;
constexpr unsigned char PONG = 4;

struct Packet {
    unsigned char kind = 0;
    unsigned sequence = 0;       // which port and which ping: echoed
    unsigned milliseconds = 0;   // since the check began: echoed, so a reply carries its own send time
    std::string number;          // 8 random bytes of this check: echoed
    std::string cookie;          // 8 bytes: the server's, returned in every ping
};

// `total_bytes` above the header is padding.
std::string build(const Packet& packet, size_t total_bytes = HEADER_BYTES);

// False for anything that is not a probe datagram of this version.
bool parse(const std::string& datagram, Packet& packet);

struct PortResult {
    int port = 0;
    bool answered = false;    // the server's challenge came back
    int pings = 0;            // small pings sent
    int pongs = 0;
    int large_pings = 0;
    int large_pongs = 0;
    double delay_ms = -1;     // the fastest round trip; -1: none
};

struct EntryResult {
    entries::Entry entry;
    std::string address;      // the IPv4 address the host resolved to; empty: it did not
    bool login = false;       // the sign-in port took a TCP connection
    PortResult lobby;
    std::vector<PortResult> match;
};

struct Report {
    std::vector<EntryResult> entries;
    long long when = 0;       // unix seconds; 0: no check ran
    std::string network;      // network::current() at that time
};

// Whether there is anything to measure: entries, a server that says its ports answer the probe (one without it
// would look blocked on every port), and not someone's own server.
bool wanted(const std::vector<entries::Entry>& list, bool server_has_probe, bool custom_server);

// Probes every entry at once; returns when every answer is in, or after policy.timeout_ms.
Report check(const std::vector<entries::Entry>& list, const entries::Policy& policy);

// Sign-in, lobby and every match port answer, large pings included.
bool usable(const EntryResult& result);

// Lost small pings in percent over the ports that answered; 100 when none did.
int loss_percent(const EntryResult& result);

// The slowest port's fastest round trip; -1 when none answered.
double delay_ms(const EntryResult& result);

// What a start showed that the check did not: the game signed in through an entry the check had passed, and its lobby
// never opened. Such an entry steps back behind the other usable ones until `retry_days` have passed, the PC is on
// another network, or every usable entry stands here (then the list is emptied: each got its one try, no loop).
struct Trouble {
    std::string network;
    std::vector<std::string> entries;
    long long when = 0;  // unix seconds of the newest
};

// "network|name,name|when" for launcher.cfg, and back; anything malformed reads as no trouble.
std::string to_text(const Trouble& trouble);
Trouble trouble_from(const std::string& text);

// The trouble that still counts now, on this network.
Trouble current_trouble(const Trouble& trouble, const entries::Policy& policy, long long now, const std::string& network);

// After a game ended: `signed_in` and `lobby_opened` are the game's own log lines of that start, `entry` what it was
// started through and `passed` whether the check had found that entry usable. True: the entry is now in trouble.
bool note_start(Trouble& trouble, const std::string& entry, bool passed, bool signed_in, bool lobby_opened,
                long long now, const std::string& network);

// The game's log says the sign-in was taken, and that the lobby opened.
bool log_signed_in(const std::string& game_log);
bool log_lobby_opened(const std::string& game_log);

// The entry to play through: `fixed` when the list has it; else the best usable one that is not in trouble (the
// list's first, unless a later one has less loss or, at equal loss, less delay, each by a whole step of the
// policy); else the best usable one; else the one with the most answering ports. -1: the report is empty.
int choose(const Report& report, const entries::Policy& policy, const std::string& fixed,
           const std::vector<std::string>& in_trouble = {});

// Every usable entry of the report is in trouble: the caller empties the list and says so.
bool all_in_trouble(const Report& report, const std::vector<std::string>& in_trouble);

// Why the chosen entry is not usable, for the page ("reach_<code>" in ui/app/texts); empty: it is.
//   tcp lobby match large: what is blocked on that entry; none: nothing answers here although the server's status loaded;
//   down: nothing answers and the status did not load either.
std::string problem(const Report& report, int chosen, bool site_answered);

// What is blocked on one entry, whatever the others do: tcp lobby match large; empty: it is usable.
std::string entry_problem(const EntryResult& result);

// The ports behind `problem`, as the player's router or provider would name them: "TCP 65000", "UDP 65002, 65004".
std::string blocked_ports(const EntryResult& result, const std::string& problem_code);

// One line for the launcher's log: every entry with its verdict, loss and delay, and the chosen one.
std::string summary(const Report& report, int chosen);

// The whole report as lines of text, for the log zip.
std::string table(const Report& report, int chosen);

// {"known":true,"entry":"low","problem":"","ports":"","loss":0,"delay":31,"when":1764000000,
//  "others":[{"entry":"main","ports":"UDP 65001"}]}; {"known":false} when no check ran.
std::string to_json(const Report& report, int chosen, bool site_answered);

// A result is used again without a new check while it is this fresh and was made on this network.
bool fresh(const Report& report, const entries::Policy& policy, long long now, const std::string& network);

}  // namespace reach
