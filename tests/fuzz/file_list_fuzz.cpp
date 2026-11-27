// Fuzz target: the signed file list; every accepted list holds only safe, distinct paths and a base.
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <set>
#include <string>

#include "../../src/app/file_list.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    std::string text(reinterpret_cast<const char*>(data), size);
    file_list::List list;
    std::string error;
    if (!file_list::parse(text, list, error)) {
        return 0;
    }
    std::set<std::string> paths;
    for (const file_list::Entry& entry : list.entries) {
        if (!file_list::safe_path(entry.path) || !paths.insert(entry.path).second || entry.size < 0) {
            abort();  // an accepted list broke the parser's own rules
        }
    }
    if (list.base.rfind("https://", 0) != 0) {
        abort();
    }
    return 0;
}
