#include "hooks.h"

#include <vector>

#include "../core/imports.h"

namespace runtime::flash {
namespace {

constexpr const char* SCALEFORM_DLL = "vostok_scaleform.dll";
constexpr const char* ADVANCE_IMPORT = "?AdvanceImpl@flash_movie@survarium@@QEAAXMI@Z";
constexpr const char* INVOKE_IMPORT = "?Invoke@flash_movie@survarium@@QEAA_NPEBDPEAUflash_value@2@PEBU32@I@Z";

using Advance = void (*)(void* movie, float seconds, unsigned flags);
using Invoke = bool (*)(void* movie, const char* path, Value* result, const Value* arguments, unsigned count);

Advance real_advance = nullptr;
Invoke real_invoke = nullptr;
std::vector<FrameWatcher> frame_watchers;  // no lock: added at start, only read afterwards
std::vector<CallFilter> call_filters;

void after_frame(void* movie, float seconds, unsigned flags) {
    real_advance(movie, seconds, flags);
    for (FrameWatcher watcher : frame_watchers) {
        watcher(movie);
    }
}

bool on_call(void* movie, const char* path, Value* result, const Value* arguments, unsigned count) {
    if (path) {
        for (CallFilter filter : call_filters) {
            if (std::optional<bool> answer = filter(movie, path, result, arguments, count)) {
                return *answer;
            }
        }
    }
    return real_invoke(movie, path, result, arguments, count);
}

}  // namespace

bool watch_frames(FrameWatcher watcher) {
    bool hooked =
        real_advance || imports::redirect(SCALEFORM_DLL, ADVANCE_IMPORT, (void*)after_frame, (void**)&real_advance);
    if (hooked) {
        frame_watchers.push_back(watcher);
    }
    return hooked;
}

bool frames_hooked() {
    return real_advance != nullptr;
}

bool filter_calls(CallFilter filter, bool first) {
    bool hooked = real_invoke || imports::redirect(SCALEFORM_DLL, INVOKE_IMPORT, (void*)on_call, (void**)&real_invoke);
    if (hooked) {
        call_filters.insert(first ? call_filters.begin() : call_filters.end(), filter);
    }
    return hooked;
}

bool calls_hooked() {
    return real_invoke != nullptr;
}

bool invoke_original(void* movie, const char* path, Value* result, const Value* arguments, unsigned count) {
    return real_invoke(movie, path, result, arguments, count);
}

}  // namespace runtime::flash
