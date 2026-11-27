#include "feature.h"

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

}  // namespace runtime
