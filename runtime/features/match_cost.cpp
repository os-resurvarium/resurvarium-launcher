// The lobby's match cost shows what the server charges to run each loadout. The game sends it with
// root.set_match_participation_cost(max, active): arrays of {dict_id, cost, amount, currency, type}, ending in one
// "Repairs" entry (type 2, dict_id 65535) whose cost is its own equipment_use_costs, 0 in 0.69d (0x2001bfbc0); the game
// only adds an entry whose cost is not 0 (0x2001bf830), so in 0.69d the Repairs entry is missing and is added here, built
// as the game builds it. Its cost becomes the loadout's running cost: its worn items (root.setup_player_profiles: dictId, original_dict_id,
// rarity_level) priced by the server's table (match_cost_table.h). The active loadout is the last
// root.select_player_profile, which the game sends before the cost (0x2001bec60). Display only: the Play check
// (0x2001bf970) keeps the game's own number.
#include <cstring>
#include <optional>
#include <vector>

#include "../core/log.h"
#include "../feature.h"
#include "../flash/hooks.h"
#include "match_cost_table.h"

namespace runtime::features::match_cost {
namespace {

constexpr unsigned REPAIRS_TYPE = 2;
constexpr unsigned NO_DICT = 0xFFFF;

Table table;
std::vector<unsigned> loadout_costs;  // by position in the last root.setup_player_profiles
unsigned active = 0;                  // the last root.select_player_profile
bool shown = false;                   // the first replacement is logged

// A member of a Flash object as an int (fallback when absent).
int member_int(const flash::Value* object, const char* name, int fallback) {
    flash::Value value;
    flash::api.construct(&value);
    flash::api.get_member(object, name, &value);
    int out = flash::api.is_undefined(&value) ? fallback : flash::api.get_int(&value);
    flash::api.destroy(&value);
    return out;
}

// root.setup_player_profiles(profiles): each loadout's running cost, by position.
void read_profiles(const flash::Value* profiles) {
    loadout_costs.clear();
    for (unsigned position = 0; position < flash::api.array_size(profiles); position++) {
        flash::Value profile;
        flash::Value items;
        flash::api.construct(&profile);
        flash::api.construct(&items);
        flash::api.get_element(profiles, position, &profile);
        flash::api.get_member(&profile, "items", &items);
        unsigned cost = 0;
        unsigned count = flash::api.is_undefined(&items) ? 0 : flash::api.array_size(&items);  // an array
        for (unsigned index = 0; index < count; index++) {
            flash::Value item;
            flash::api.construct(&item);
            flash::api.get_element(&items, index, &item);
            if (flash::api.is_object(&item)) {
                int dict_id = member_int(&item, "dictId", -1);
                if (dict_id >= 0) {
                    cost += item_cost(table, static_cast<unsigned>(dict_id), member_int(&item, "original_dict_id", -1),
                                      member_int(&item, "rarity_level", 0));
                }
            }
            flash::api.destroy(&item);
        }
        loadout_costs.push_back(cost);
        flash::api.destroy(&items);
        flash::api.destroy(&profile);
    }
}

void set_uint_member(flash::Value* object, const char* name, unsigned value) {
    flash::Value number;
    flash::api.construct(&number);
    flash::api.set_uint(&number, value);
    flash::api.set_member(object, name, &number);
    flash::api.destroy(&number);
}

// A Repairs entry as the game makes one (0x2001bf830: type, cost, currency, dict_id), added to the array.
void add_repairs(void* movie, flash::Value* entries, unsigned cost) {
    flash::Value entry;
    flash::api.construct(&entry);
    flash::api.create_object(movie, &entry);
    set_uint_member(&entry, "type", REPAIRS_TYPE);
    set_uint_member(&entry, "cost", cost);
    set_uint_member(&entry, "currency", 0);
    set_uint_member(&entry, "dict_id", NO_DICT);
    flash::api.push_back(entries, &entry);
    flash::api.destroy(&entry);
}

// The Repairs entry of one cost array gets `cost`; without one (the game's own cost is 0) one is added.
void set_repairs(void* movie, flash::Value* entries, unsigned cost) {
    bool found = false;
    for (unsigned index = 0; index < flash::api.array_size(entries); index++) {
        flash::Value entry;
        flash::api.construct(&entry);
        flash::api.get_element(entries, index, &entry);
        if (flash::api.is_object(&entry) && member_int(&entry, "type", -1) == static_cast<int>(REPAIRS_TYPE) &&
            member_int(&entry, "dict_id", -1) == static_cast<int>(NO_DICT)) {
            set_uint_member(&entry, "cost", cost);  // the entry is the array's object: the movie sees it
            found = true;
        }
        flash::api.destroy(&entry);
    }
    if (!found && cost > 0 && flash::api.create_object && flash::api.push_back) {
        add_repairs(movie, entries, cost);
    }
}

void show_costs(void* movie, flash::Value* arguments) {
    unsigned most = 0;
    for (unsigned cost : loadout_costs) {
        most = cost > most ? cost : most;
    }
    unsigned current = active < loadout_costs.size() ? loadout_costs[active] : 0;
    set_repairs(movie, &arguments[0], most);
    set_repairs(movie, &arguments[1], current);
    if (!shown) {
        shown = true;
        log::line("match cost: loadout %u runs at %u silver a match, the costliest at %u", active + 1, current, most);
    }
}

// Every call the game makes into a movie (flash/hooks.h); never answers it.
std::optional<bool> on_call(void* movie, const char* path, flash::Value*, const flash::Value* arguments, unsigned count) {
    if (count >= 1 && strcmp(path, "root.setup_player_profiles") == 0 && !flash::api.is_undefined(&arguments[0])) {
        read_profiles(&arguments[0]);
    } else if (count >= 1 && strcmp(path, "root.select_player_profile") == 0) {
        active = flash::api.get_uint(&arguments[0]);
    } else if (count >= 2 && strcmp(path, "root.set_match_participation_cost") == 0 && !loadout_costs.empty()) {
        show_costs(movie, const_cast<flash::Value*>(arguments));  // the game's own arrays, changed before the movie reads them
    }
    return std::nullopt;
}

// Only with the server's table and the game's movies.
bool install(const Start& start) {
    if (!start.flash) {
        return true;
    }
    table = parse(joined(start.settings.options));
    if (table.items.empty()) {
        return true;
    }
    if (!flash::api.get_int || !flash::api.get_uint || !flash::api.set_uint || !flash::api.array_size ||
        !flash::api.get_element) {
        log::line("match cost: the movie accessors are missing, the game's own cost stays");
        return true;
    }
    bool added = flash::filter_calls(on_call);
    log::line("match cost: %zu items priced, %s", table.items.size(), added ? "shown in the lobby" : "not shown");
    return added;
}

}  // namespace

const Registration registration{{"match_cost", install}};

}  // namespace runtime::features::match_cost
