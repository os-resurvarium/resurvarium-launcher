// Packages' texts in the game's movies.
#include "mod_hud.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../core/log.h"
#include "../feature.h"
#include "../flash/hooks.h"

namespace runtime::features::mod_hud {
namespace {

std::vector<std::pair<std::string, std::string>> texts;

// The game's translator leaves package keys as they are. "key|N" fills {n} with N.
void translate_hud_text(const char* path, const flash::Value* arguments, unsigned count) {
    if (count < 1 || texts.empty() || strcmp(path, "root.show_text_msg") != 0) {
        return;
    }
    auto* box = const_cast<flash::Value*>(&arguments[0]);
    flash::Value message;
    flash::api.construct(&message);
    flash::api.get_member(box, "msg", &message);
    const char* raw = flash::api.is_undefined(&message) ? nullptr : flash::api.get_string(&message);
    std::string key = raw ? raw : "";
    flash::api.destroy(&message);
    std::string number;
    size_t bar = key.find('|');
    if (bar != std::string::npos) {
        number = key.substr(bar + 1);
        key.resize(bar);
    }
    const std::string* found = text_for(key);
    if (!found) {
        return;
    }
    std::string shown = *found;
    size_t slot = shown.find("{n}");
    if (slot != std::string::npos) {
        shown.replace(slot, 3, number);
    }
    flash::Value replacement;
    flash::api.construct(&replacement);
    flash::api.set_string(&replacement, shown.c_str());
    flash::api.set_member(box, "msg", &replacement);
    flash::api.destroy(&replacement);
}

void add_texts(void* movie, const flash::Value* arguments) {
    auto* table = const_cast<flash::Value*>(&arguments[0]);
    for (const auto& [key, value] : texts) {
        flash::Value entry;
        flash::api.construct(&entry);
        flash::api.set_string(&entry, value.c_str());
        flash::api.set_member(table, key.c_str(), &entry);
        flash::api.destroy(&entry);
    }
    const char* url = flash::api.get_file_url(movie);
    log::line("texts: %zu mod texts added for %s", texts.size(), url ? url : "?");
}

size_t read_texts(const std::wstring& path) {
    std::ifstream in(path, std::ios::binary);
    std::string row;
    while (std::getline(in, row)) {
        size_t tab = row.find('\t');
        if (tab != std::string::npos && tab > 0) {
            texts.emplace_back(row.substr(0, tab), row.substr(tab + 1));
        }
    }
    return texts.size();
}

std::optional<bool> on_call(void* movie, const char* path, flash::Value*, const flash::Value* arguments,
                            unsigned count) {
    translate_hud_text(path, arguments, count);
    if (count >= 1 && !texts.empty() && strcmp(path, "root.set_localization_data") == 0) {
        add_texts(movie, arguments);
    }
    return std::nullopt;
}

bool install(const Start& start) {
    if (!start.packages || !start.patched || !start.flash || start.settings.texts_file.empty()) {
        return true;
    }
    size_t count = read_texts(start.settings.texts_file);
    bool added = count > 0 && flash::filter_calls(on_call);
    log::line("mod texts: %zu, %s", count, added ? "added to every movie" : "not used");
    return count == 0 || added;
}

}  // namespace

const std::string* text_for(const std::string& key) {
    auto found = std::find_if(texts.begin(), texts.end(), [&](const auto& row) { return row.first == key; });
    return found == texts.end() ? nullptr : &found->second;
}

bool has_texts() {
    return !texts.empty();
}

const Registration registration{{"mod_hud", install}};

}  // namespace runtime::features::mod_hud
