// What the server charges a match for each worn item, for the lobby's match cost: runtime.cfg match_cost_1,
// match_cost_2 ... (the launcher splits the match_cost table the server's launcher.json carries).
#pragma once
#include <map>
#include <string>
#include <unordered_map>

namespace runtime::features::match_cost {

struct Entry {
    unsigned cost = 0;  // silver a match without modifications
    int rarity = 0;     // the item's base rarity: the game shows base + modifications (at most 3)
};

struct Table {
    double per_modifier = 0;  // each modification adds this share of the cost
    std::unordered_map<unsigned, Entry> items;  // dict id -> its entry
};

constexpr unsigned NO_DICT = 65535;
constexpr int MAX_RARITY = 3;

// The options match_cost_1, match_cost_2 ... joined in order (the first missing number ends them).
std::string joined(const std::map<std::string, std::string>& options);

// "m=<per modifier>;<cost>/<rarity>=<dict id>,<dict id>;..." -> the table; a malformed part is skipped.
Table parse(const std::string& text);

// One worn item's silver a match: by its dict id, else its original's (a skin); the modifications its rarity level
// shows beyond the base. 0 for what the table lacks.
unsigned item_cost(const Table& table, unsigned dict_id, int original_dict_id, int rarity_level);

}  // namespace runtime::features::match_cost
