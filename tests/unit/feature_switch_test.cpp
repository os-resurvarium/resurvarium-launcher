// The release's kill switch in the runtime (runtime/feature.h): a feature named by runtime.cfg's feature_off is never
// installed. Stand-in features: no game needed.
#include <cstdio>
#include <string>
#include <vector>

#include "../../runtime/core/settings.h"
#include "../../runtime/feature.h"

namespace {

int failures = 0;
int banner_installs = 0;
int cursor_installs = 0;
int command_installs = 0;
int broken_installs = 0;
int deferred_runs = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += ok ? 0 : 1;
}

bool install_banner(const runtime::Start&) {
    banner_installs++;
    return true;
}

bool install_cursor(const runtime::Start&) {
    cursor_installs++;
    return true;
}

bool install_command(const runtime::Start&) {
    command_installs++;
    return true;
}

bool install_broken(const runtime::Start&) {
    broken_installs++;
    return false;
}

void run_deferred() {
    deferred_runs++;
}

}  // namespace

int main() {
    using runtime::Installed;
    std::vector<runtime::Feature> list = {
        {"victory_banner", install_banner, run_deferred},
        {"cursor_fix", install_cursor},
        {"command_line", install_command, nullptr, nullptr, true},
        {"broken", install_broken},
    };
    runtime::Settings settings = runtime::parse_settings(
        "release = 5\r\n"
        "feature_off = victory_banner\r\n"
        "feature_off = command_line\r\n"
        "feature_off = not_a_feature\r\n");
    expect(settings.features_off.size() == 3 && settings.features_off[0] == "victory_banner" && settings.problems.empty(),
           "runtime.cfg's feature_off lines are read, one feature a line");
    runtime::Start start{settings, false, true, false};
    std::vector<Installed> states = runtime::install_features(start, list);
    expect(states.size() == 4 && states[0] == Installed::off && banner_installs == 0,
           "a feature the release switches off is not installed: its install never runs");
    expect(states[1] == Installed::yes && cursor_installs == 1, "a feature the list does not name is installed");
    expect(states[2] == Installed::yes && command_installs == 1,
           "an essential feature cannot be switched off (the others' deferred work runs through it)");
    expect(states[3] == Installed::failed && broken_installs == 1, "a failed install is told apart from a switched-off one");

    runtime::Settings plain = runtime::parse_settings("release = 5\r\n");
    runtime::Start plain_start{plain, false, true, false};
    std::vector<Installed> all = runtime::install_features(plain_start, list);
    expect(all[0] == Installed::yes && banner_installs == 1, "without the line the same feature is installed");
    expect(deferred_runs == 0, "deferred work is queued for the game's start, not run by the install");
    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
