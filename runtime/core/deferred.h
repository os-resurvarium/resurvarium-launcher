// Work that must not run under the loader lock; it runs at the game's first GetCommandLine call (command_line.cpp).
#pragma once

namespace runtime::deferred {

void add(void (*work)());

void run();

}  // namespace runtime::deferred
