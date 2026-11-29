// The ways into the server and the connection check's values, as the signed release lists them (docs/release.md).
#pragma once
#include <string>
#include <vector>

namespace entries {

// One way in: the sign-in port (TCP) and the lobby and match ports (UDP) a game that signs in there is told.
struct Entry {
    std::string name;
    std::string host;
    int login = 0;
    int lobby = 0;
    std::vector<int> match;
};

// How the connection check runs and chooses; the signed release's "check" may move each value within its range.
struct Policy {
    int timeout_ms = 1500;   // the whole check ends here; it ends earlier once every answer is in
    int pings = 4;           // small pings per port
    int large_pings = 2;     // pings of large_bytes per port: a path that drops full-size packets shows here
    int large_bytes = 1200;
    int valid_minutes = 10;  // Play uses a result this fresh without checking again
    int loss_step = 25;      // a later entry is preferred only when it loses this many percent less ...
    int delay_step_ms = 40;  // ... or, at equal loss, answers this much faster
    int retry_days = 7;      // an entry whose lobby did not open although the check passed is tried again after this
};

// The release's entries in its order (the first is preferred); an unsound entry is left out, at most 8 are read.
std::vector<Entry> listed(const std::string& signed_body);

Policy policy(const std::string& signed_body);

// "host:port" of the entry's sign-in, as the game's -server option takes it.
std::string server_of(const Entry& entry);

// The entry's name: lower-case letters, digits, _ and -, at most 20.
bool valid_name(const std::string& name);

// The player's settings as far as they decide the way in: launcher.cfg's `server` (the build's unless a line names
// another) and `entry` (auto or a name).
struct Choice {
    std::string server;          // host:port
    std::string default_server;  // the build's
    std::string entry = "auto";
};

// `server` is neither the build's nor an entry's sign-in: someone's own server, used as it is and never measured.
bool custom_server(const Choice& choice, const std::vector<Entry>& list);

// The entry the player fixed: by name, or by a `server` line that names an entry's sign-in. Empty: automatic.
std::string fixed_entry(const Choice& choice, const std::vector<Entry>& list);

// The entry the game starts through: `measured` (the connection check's choice) when there is one, else the fixed
// one, else the list's first: a server whose ports cannot be measured is entered the way the release prefers.
// Empty: no entries, or a custom server.
std::string start_entry(const Choice& choice, const std::vector<Entry>& list, const std::string& measured);

// host:port the game's -server option gets: the start entry's sign-in, or `choice.server` without one.
std::string start_server(const Choice& choice, const std::vector<Entry>& list, const std::string& measured);

}  // namespace entries
