// Hooks for features: after every frame of every movie, and every call the game makes into a movie.
#pragma once
#include <optional>

#include "bridge.h"

namespace runtime::flash {

using FrameWatcher = void (*)(void* movie);
bool watch_frames(FrameWatcher watcher);
bool frames_hooked();

// An answer ends the call there as Invoke's result; no answer passes it on.
using CallFilter = std::optional<bool> (*)(void* movie, const char* path, Value* result, const Value* arguments,
                                           unsigned count);
// first: the filter sees every call before the filters added earlier (one that prepares a call for the others).
bool filter_calls(CallFilter filter, bool first = false);
bool calls_hooked();

// Past every filter: for calls the runtime makes itself.
bool invoke_original(void* movie, const char* path, Value* result, const Value* arguments, unsigned count);

}  // namespace runtime::flash
