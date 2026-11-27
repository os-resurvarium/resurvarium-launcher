// Text and path helpers.
#pragma once
#include <windows.h>

#include <string>

namespace runtime::text {

std::string narrow(const std::wstring& text);  // to UTF-8
std::wstring widen(const char* text, UINT code_page);
std::wstring lower(std::wstring text);
std::wstring full_path(const wchar_t* path);

}  // namespace runtime::text
