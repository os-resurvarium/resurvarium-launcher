// The one game build the runtime's addresses belong to: checked before any of them is read or changed.
#pragma once

namespace runtime::build {

// `image` is a loaded module's base: the 0.69d exe's link time and image size in its PE headers.
bool headers_match(const void* image);

// The process's exe is the 0.69d survarium.exe, loaded at its fixed base.
bool known();

}  // namespace runtime::build
