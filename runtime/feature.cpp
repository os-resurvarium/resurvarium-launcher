#include "feature.h"

#include <algorithm>

#include "core/deferred.h"
#include "core/log.h"

namespace runtime {
namespace {

// A function's static exists before first use, even while other statics are still being made.
std::vector<Feature>& registered() {
    static std::vector<Feature> list;
    return list;
}

}  // namespace

Registration::Registration(const Feature& feature) {
    registered().push_back(feature);
}

const std::vector<Feature>& registered_features() {
    return registered();
}

bool switched_off(const Settings& settings, const Feature& feature) {
    const std::vector<std::string>& names = settings.features_off;
    return !feature.essential && std::find(names.begin(), names.end(), feature.name) != names.end();
}

std::vector<Installed> install_features(const Start& start, const std::vector<Feature>& list) {
    std::vector<Installed> states;
    for (const Feature& feature : list) {
        if (switched_off(start.settings, feature)) {
            log::line("feature '%s' is switched off by the release list: not installed", feature.name);
            states.push_back(Installed::off);
            continue;
        }
        bool done = feature.install(start);
        if (done && feature.deferred) {
            deferred::add(feature.deferred);
        }
        if (!done) {
            log::line("feature '%s' not installed", feature.name);
        }
        states.push_back(done ? Installed::yes : Installed::failed);
    }
    return states;
}

}  // namespace runtime
