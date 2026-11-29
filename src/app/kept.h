// This PC's copy of the last signed release it accepted, for the starts when the server gives none.
#pragma once
#include <string>

namespace kept {

// launcher.json's two signed fields as they were kept, or empty. The caller verifies it like a fresh answer, so a
// changed copy (signature) or an older one (sequence) is refused.
std::string read();

// Keeps `launcher_json`'s signed text and signature; writes nothing when they are the kept ones already.
void write(const std::string& launcher_json);

}  // namespace kept
