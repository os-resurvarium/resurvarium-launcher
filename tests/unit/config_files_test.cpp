// The launcher's settings file (launcher.cfg), in a scratch LOCALAPPDATA: never the player's own.
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <string>

#include "../../src/app/settings.h"
#include "../../src/core.h"

namespace fs = std::filesystem;

namespace {

int failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failures += ok ? 0 : 1;
}

void write(const fs::path& path, const std::string& data) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary | std::ios::trunc) << data;
}

bool has_line(const std::string& text, const std::string& start) {
    return text.rfind(start, 0) == 0 || text.find("\n" + start) != std::string::npos;
}

void saved_endpoints(const fs::path& config) {
    settings::Settings values;
    settings::save(values);
    std::string text = core::read_file(config);
    expect(!has_line(text, "server =") && !has_line(text, "site ="), "the build's default site and server are not saved");

    values.server = "test.example.org:65000";
    values.site = "test.example.org";
    settings::save(values);
    text = core::read_file(config);
    settings::Settings read_back = settings::load();
    expect(has_line(text, "server = test.example.org:65000") && has_line(text, "site = test.example.org") &&
               read_back.server == values.server && read_back.site == values.site,
           "a chosen site and server are saved and read back");
}

void old_defaults_dropped(const fs::path& config) {
    if (DEFAULT_SITE[0] == '\0' || DEFAULT_SERVER[0] == '\0') {
        std::printf("skip a launcher.cfg holding the defaults: this build has none\n");
        return;
    }
    write(config, std::string("# an older launcher's file\nvoice = auto\nserver = ") + DEFAULT_SERVER + "\nsite = " +
                      DEFAULT_SITE + "\nrelease_sequence = 42\n");
    settings::Settings values = settings::load();
    std::string text = core::read_file(config);
    expect(values.server == DEFAULT_SERVER && values.site == DEFAULT_SITE && values.release_sequence == 42,
           "an older launcher.cfg with the defaults reads as before");
    expect(!has_line(text, "server =") && !has_line(text, "site =") && has_line(text, "release_sequence = 42"),
           "... and loses them, keeping the rest");
}

}  // namespace

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    fs::path root = fs::path(temp) / L"resurvarium_config_files_test";
    fs::remove_all(root);
    fs::create_directories(root);
    SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str());
    fs::path config = settings::data_folder() / L"launcher.cfg";

    saved_endpoints(config);
    old_defaults_dropped(config);

    fs::remove_all(root);
    std::printf("%s\n", failures ? "FAILED" : "all passed");
    return failures ? 1 : 0;
}
