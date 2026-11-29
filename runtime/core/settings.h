// The runtime's settings: runtime.cfg for the proxy, environment variables for the starter's DLL.
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace runtime {

struct Settings {
    std::wstring game_folder;  // lower case, no trailing backslash
    std::wstring mounts_file;  // "resources.NN.db<TAB>real path" per line, UTF-8
    std::vector<std::pair<std::wstring, std::wstring>> mounts;  // resources.NN.db -> package file
    std::wstring texts_file;   // "key<TAB>text" per line, UTF-8
    std::wstring log_file;
    bool self_test = false;

    // what a direct start of survarium.exe adds when its command line lacks it
    std::wstring server;        // host:port
    std::wstring localization;
    std::wstring profile;       // -product_name
    std::wstring launcher;
    long long checked = 0;      // unix seconds of the launcher's last check (0: never)
    bool stale_check = false;
    long long stale_after_s = 24 * 3600;
    long long release = 0;
    std::vector<std::string> features_off;  // features the signed release switches off: never installed (feature.h)

    std::map<std::string, std::string> options;  // keys the core does not know, for features (UTF-8)
    std::vector<std::string> problems;

    std::string option(const std::string& key) const;
};

Settings settings_from_environment();

// Relative paths are not resolved: the launcher writes absolute ones.
Settings parse_settings(const std::string& text);

std::wstring environment(const wchar_t* name);

}  // namespace runtime
