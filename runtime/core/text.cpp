#include "text.h"

namespace runtime::text {

std::string narrow(const std::wstring& text) {
    int size = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.c_str(), (int)text.size(), out.data(), size, nullptr, nullptr);
    return out;
}

std::wstring widen(const char* text, UINT code_page) {
    int size = MultiByteToWideChar(code_page, 0, text, -1, nullptr, 0);
    std::wstring out(size > 0 ? size - 1 : 0, L'\0');
    if (size > 1) {
        MultiByteToWideChar(code_page, 0, text, -1, out.data(), size);
    }
    return out;
}

std::wstring lower(std::wstring text) {
    if (!text.empty()) {
        CharLowerBuffW(text.data(), (DWORD)text.size());
    }
    return text;
}

std::wstring full_path(const wchar_t* path) {
    wchar_t buffer[MAX_PATH * 4];
    DWORD length = GetFullPathNameW(path, MAX_PATH * 4, buffer, nullptr);
    return (length && length < MAX_PATH * 4) ? lower(std::wstring(buffer, length)) : lower(path);
}

}  // namespace runtime::text
