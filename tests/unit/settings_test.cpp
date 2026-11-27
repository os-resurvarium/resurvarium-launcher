// The runtime's settings file (runtime/core/settings.h, runtime.cfg): what is read, and what is refused.
#include <windows.h>

#include <cstdio>
#include <string>

#include "../../runtime/core/settings.h"

namespace {

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += ok ? 0 : 1;
}

}  // namespace

int main() {
    std::string text =
        "# written by the launcher\r\n"
        "game = D:\\Games\\Survarium\\game\\\r\n"
        "server = play.resurvarium.net:65000\r\n"
        "localization = russian\r\n"
        "profile = Survarium-Steam\r\n"
        "mount = resources.76.db | C:\\Data\\my_package.db\r\n"
        "mount = resources.77.db|C:\\Data\\Пакет 1.db\r\n"
        "checked = 1764000000\r\n"
        "stale_after_hours = 48\r\n"
        "release = 214\r\n"
        "self_test = 1\r\n"
        "colour = blue\r\n";
    runtime::Settings settings = runtime::parse_settings(text);
    expect(settings.game_folder == L"d:\\games\\survarium\\game", "the game folder: lower case, no trailing backslash");
    expect(settings.server == L"play.resurvarium.net:65000" && settings.localization == L"russian" &&
               settings.profile == L"Survarium-Steam",
           "server, language and profile");
    expect(settings.mounts.size() == 2 && settings.mounts[0].first == L"resources.76.db" &&
               settings.mounts[0].second == L"C:\\Data\\my_package.db",
           "a mount: name and path, spaces around the bar dropped");
    expect(settings.mounts.size() == 2 && settings.mounts[1].second == L"C:\\Data\\\x041f\x0430\x043a\x0435\x0442 1.db",
           "a mount path in UTF-8 (Cyrillic)");
    expect(settings.checked == 1764000000 && settings.stale_after_s == 48 * 3600 && settings.release == 214,
           "numbers");
    expect(settings.self_test, "switches");
    expect(settings.option("colour") == "blue" && settings.option("size").empty(), "other keys are kept for features");
    expect(!settings.stale_check, "the stale check is off unless runtime.cfg turns it on");
    expect(runtime::parse_settings("stale_check = 1\n").stale_check, "stale_check = 1 turns it on");
    expect(settings.problems.empty(), "an unknown key is not a problem");

    runtime::Settings bad = runtime::parse_settings(
        "mount = ..\\..\\Windows\\system32\\kernel32.dll | C:\\evil.dll\n"
        "mount = resources.7x.db | C:\\a.db\n"
        "mount = resources.76.db\n"
        "checked = -5\n"
        "release = 12abc\n"
        "stale_after_hours = 99999999\n"
        "no equals sign here\n" +
        std::string("log = ") + std::string(5000, 'x') + "\n");
    expect(bad.mounts.empty(), "a mount must be resources.NN.db with a path: nothing else can be shadowed");
    expect(bad.checked == 0 && bad.release == 0 && bad.stale_after_s == 24 * 3600, "bad numbers keep the defaults");
    expect(bad.log_file.empty(), "a value too long is refused, not cut");
    expect(bad.problems.size() == 8, "every refused line is named");

    expect(runtime::parse_settings("").mounts.empty(), "an empty file is no settings");
    std::printf(failures ? "%d FAILED\n" : "all passed\n", failures);
    return failures ? 1 : 0;
}
