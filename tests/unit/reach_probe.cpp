// The connection check from the command line, for tests against a real server and for support:
//   reach_probe <host> <sign-in port> <lobby port> <match port>[,<match port>...]
// Prints the check's table; exit 0 when the entry is usable.
#include <cstdio>
#include <cstdlib>
#include <string>

#include "../../src/app/entries.h"
#include "../../src/app/reach.h"

int main(int argc, char** argv) {
    if (argc < 5) {
        std::printf("usage: reach_probe <host> <sign-in port> <lobby port> <match port>[,<match port>...]\n");
        return 2;
    }
    entries::Entry entry;
    entry.name = "given";
    entry.host = argv[1];
    entry.login = std::atoi(argv[2]);
    entry.lobby = std::atoi(argv[3]);
    std::string ports = argv[4];
    size_t at = 0;
    while (at < ports.size()) {
        entry.match.push_back(std::atoi(ports.c_str() + at));
        size_t comma = ports.find(',', at);
        at = comma == std::string::npos ? ports.size() : comma + 1;
    }
    entries::Policy policy;
    reach::Report report = reach::check({entry}, policy);
    std::printf("%s", reach::table(report, 0).c_str());
    return reach::usable(report.entries[0]) ? 0 : 1;
}
