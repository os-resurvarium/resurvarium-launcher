// The start sequence inside DllMain: packages first, then every registered feature.
#include "runtime.h"

#include <windows.h>

#include <vector>

#include "../src/common.h"
#include "core/build.h"
#include "core/deferred.h"
#include "core/log.h"
#include "core/settings.h"
#include "feature.h"
#include "features/package_patches.h"
#include "flash/bridge.h"
#include "self_test.h"
#include "vfs/mounts.h"

namespace runtime {
namespace {

bool mount_packages(const Settings& settings) {
    mounts::set_game_folder(settings.game_folder);
    if (!settings.mounts_file.empty()) {
        mounts::read(settings.mounts_file);
    }
    for (const auto& [name, path] : settings.mounts) {
        mounts::add(name, path);
    }
    return !mounts::all().empty();
}

std::vector<bool> install_features(const Start& start) {
    std::vector<bool> installed;
    for (const Feature& feature : registered_features()) {
        bool done = feature.install(start);
        if (done && feature.deferred) {
            deferred::add(feature.deferred);
        }
        if (!done) {
            log::line("feature '%s' not installed", feature.name);
        }
        installed.push_back(done);
    }
    return installed;
}

}  // namespace

void start(const Settings& settings) {
    log::open(settings.log_file);
    log::line("runtime started in pid %lu", GetCurrentProcessId());
    for (const std::string& problem : settings.problems) {
        log::line("runtime.cfg: %s (skipped)", problem.c_str());
    }
    // every patch site is an address in the 0.69d exe: another build is left exactly as it is (a self-test fails)
    if (!build::known()) {
        log::line("this survarium.exe is not the 0.69d build (load address, link time or size differ): no change made");
        return;
    }
    bool packages = mount_packages(settings);
    // Without packages the game stays as shipped: the signature patch and the file redirects exist only for them.
    bool patched = !packages || features::package_patches::apply();
    if (patched && packages) {
        features::package_patches::apply_surface_list();  // big maps come as packages
    }
    std::vector<bool> installed = install_features(Start{settings, packages, patched, flash::resolve()});
    int redirected = (patched && packages) ? mounts::install() : 0;
    log::line("%s: %d file imports hooked, %zu archive(s), %zu feature(s)",
              patched ? "ready" : "NOT PATCHED (the packages are not used)", redirected, mounts::all().size(),
              registered_features().size());

    if (settings.self_test) {
        bool passed = patched && self_test(settings, installed);
        log::close();
        TerminateProcess(GetCurrentProcess(), passed ? SELFTEST_PASSED : SELFTEST_FAILED);
    }
}

}  // namespace runtime
