// The lobby's match cost table (runtime/features/match_cost_table.h): launcher.json's match_cost through runtime.cfg
// (src/app/runtime_files.h) into the runtime's table, and an item's cost from what the game shows of it.
#include <windows.h>

#include <cstdio>
#include <string>

#include "../../runtime/core/settings.h"
#include "../../runtime/features/match_cost_table.h"
#include "../../src/app/runtime_files.h"

namespace {

int failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failures += ok ? 0 : 1;
}

}  // namespace

int main() {
    using namespace runtime::features::match_cost;

    // the server's form: per modification, then cost/base rarity=dict ids
    Table table = parse("m=0.05;1050/0=101,102;600/3=201;bad;7/9=301;12/0=x,103,70000");
    expect(table.per_modifier == 0.05, "the share a modification adds");
    expect(table.items.size() == 4, "every good dict id, nothing of a malformed part (rarity 9, id 70000, x)");
    expect(item_cost(table, 101, -1, 0) == 1050, "a plain item: its cost");
    expect(item_cost(table, 101, -1, 3) == 1208, "three modifications: +15 %, rounded (1207.5)");
    expect(item_cost(table, 201, -1, 3) == 600, "base rarity 3: the game caps at 3, no modification shows");
    expect(item_cost(table, 999, 102, 1) == 1103, "a skin: its original's cost (1050 + 5 %)");
    expect(item_cost(table, 999, -1, 0) == 0, "what the table lacks costs nothing");
    expect(parse("m=7").per_modifier == 0, "a share above 1 is refused");

    // the launcher writes it into runtime.cfg in lines under the runtime's limit; the runtime joins them back
    std::string groups;
    for (int group = 0; group < 400; group++) {
        groups += ";" + std::to_string(100 + group) + "/0=" + std::to_string(1000 + group);
    }
    runtime_files::Config config;
    config.match_cost = runtime_files::checked_match_cost("m=0.05" + groups);
    std::string text = runtime_files::text("C:\\Games\\Survarium", config);
    runtime::Settings settings = runtime::parse_settings(text);
    expect(settings.problems.empty(), "every line of the table is taken");
    expect(settings.options.count("match_cost_3") == 1, "a long table spans several lines");
    Table read = parse(joined(settings.options));
    expect(read.items.size() == 400 && read.per_modifier == 0.05, "the runtime reads back the whole table");
    expect(item_cost(read, 1399, -1, 0) == 499, "the last group too");

    expect(runtime_files::checked_match_cost("m=0.05;1/0=1\nmount = x").empty(), "anything but the table's characters");
    expect(runtime_files::checked_match_cost(std::string(70000, '1')).empty(), "a table too long");
    runtime_files::Config empty;
    expect(runtime_files::text("C:\\Games\\Survarium", empty).find("match_cost") == std::string::npos,
           "no table, no lines");

    // the Steam switch (runtime/features/steam.cpp) takes the same way, and only when it is on
    config.steam = true;
    expect(runtime::parse_settings(runtime_files::text("C:\\Games\\Survarium", config)).option("steam") == "1",
           "Steam on: the runtime reads steam = 1");
    expect(runtime::parse_settings(runtime_files::text("C:\\Games\\Survarium", empty)).option("steam").empty(),
           "Steam off: no line");

    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
