// The files built into the launcher's exe: its page and the runtime's proxy DLL.
#pragma once
#include <string>
#include <string_view>

namespace resources {

bool page(const std::wstring& path, std::string_view& bytes, const wchar_t*& content_type);

// Empty when the exe lacks it.
const std::string& proxy();
const std::string& proxy_sha256();

}  // namespace resources
