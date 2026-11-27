// The packages' texts, for features that show them.
#pragma once
#include <string>

namespace runtime::features::mod_hud {

// The package text of a key, or null.
const std::string* text_for(const std::string& key);

// True once a texts file was read.
bool has_texts();

}  // namespace runtime::features::mod_hud
