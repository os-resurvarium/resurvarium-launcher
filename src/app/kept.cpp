#include "kept.h"

#include <filesystem>

#include "../core.h"
#include "disk.h"
#include "json.h"
#include "settings.h"

namespace kept {

namespace {

std::filesystem::path file() {
    return settings::data_folder() / L"release.json";
}

}  // namespace

std::string read() {
    return core::read_file(file());
}

void write(const std::string& launcher_json) {
    std::string text = "{\"signed\":" + json::quote(json::string_field(launcher_json, "signed")) +
                       ",\"signature\":" + json::quote(json::string_field(launcher_json, "signature")) + "}\n";
    if (text != read()) {
        disk::write_whole(file(), text);
    }
}

}  // namespace kept
