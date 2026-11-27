// The runtime's log: each line is flushed at once so a crash loses nothing.
#pragma once
#include <string>

namespace runtime::log {

void open(const std::wstring& path);
void close();

void line(const char* format, ...);

}  // namespace runtime::log
