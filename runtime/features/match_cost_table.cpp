// The match cost table: parsing what the launcher wrote, an item's cost (match_cost_table.h).
#include "match_cost_table.h"

#include <cmath>
#include <cstdlib>

namespace runtime::features::match_cost {
namespace {

constexpr unsigned MAX_COST = 10000000;  // silver a match: anything above is not a cost the server sends
constexpr unsigned MAX_OPTIONS = 99;

// A whole unsigned number (digits only) not above `most`; false otherwise.
bool whole(const std::string& text, unsigned most, unsigned& out) {
    if (text.empty() || text.size() > 9 || text.find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    unsigned long value = std::strtoul(text.c_str(), nullptr, 10);
    if (value > most) {
        return false;
    }
    out = static_cast<unsigned>(value);
    return true;
}

void add_group(Table& table, const std::string& part) {
    size_t slash = part.find('/');
    size_t equals = part.find('=');
    unsigned cost = 0;
    unsigned rarity = 0;
    if (slash == std::string::npos || equals == std::string::npos || slash > equals ||
        !whole(part.substr(0, slash), MAX_COST, cost) ||
        !whole(part.substr(slash + 1, equals - slash - 1), MAX_RARITY, rarity)) {
        return;
    }
    size_t start = equals + 1;
    while (start <= part.size()) {
        size_t comma = part.find(',', start);
        size_t end = comma == std::string::npos ? part.size() : comma;
        unsigned dict_id = 0;
        if (whole(part.substr(start, end - start), NO_DICT - 1, dict_id)) {
            table.items[dict_id] = Entry{cost, static_cast<int>(rarity)};
        }
        start = end + 1;
    }
}

}  // namespace

std::string joined(const std::map<std::string, std::string>& options) {
    std::string out;
    for (unsigned number = 1; number <= MAX_OPTIONS; number++) {
        auto found = options.find("match_cost_" + std::to_string(number));
        if (found == options.end()) {
            break;
        }
        out += (out.empty() || found->second.empty() ? "" : ";") + found->second;
    }
    return out;
}

Table parse(const std::string& text) {
    Table table;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find(';', start);
        std::string part = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
        if (part.rfind("m=", 0) == 0) {
            double share = std::strtod(part.c_str() + 2, nullptr);
            table.per_modifier = share >= 0 && share <= 1 ? share : 0;
        } else {
            add_group(table, part);
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return table;
}

unsigned item_cost(const Table& table, unsigned dict_id, int original_dict_id, int rarity_level) {
    auto found = table.items.find(dict_id);
    if (found == table.items.end() && original_dict_id > 0) {
        found = table.items.find(static_cast<unsigned>(original_dict_id));
    }
    if (found == table.items.end()) {
        return 0;
    }
    int modifications = rarity_level - found->second.rarity;
    modifications = modifications < 0 ? 0 : (modifications > MAX_RARITY ? MAX_RARITY : modifications);
    return static_cast<unsigned>(std::lround(found->second.cost * (1 + table.per_modifier * modifications)));
}

}  // namespace runtime::features::match_cost
