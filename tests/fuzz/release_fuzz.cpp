// Fuzz target: launcher.json from the network (src/app/release.h, json.h). Nothing unsigned may ever verify.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <string>

#include "../../src/app/json.h"
#include "../../src/app/release.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string text(reinterpret_cast<const char*>(data), size);
    if (release::verify(text, 0).valid) {
        abort();  // only the release key's owner can make a valid release
    }
    json::string_field(text, "signed");
    json::int_field(text, "sequence", 0);
    json::bool_field(text, "ranked", false);
    json::quote(text);
    return 0;
}
