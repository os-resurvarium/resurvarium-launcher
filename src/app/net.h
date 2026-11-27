// HTTPS with WinHTTP: no library of ours, the system's TLS and certificate store.
#pragma once
#include <filesystem>
#include <functional>
#include <string>

namespace net {

// Resumes after `offset` when the host allows ranges (206), else starts over (200); 0: no connection.
// `on_data` gets the file's size after each chunk and returns false to stop.
int download_to(const std::wstring& host, const std::wstring& path, const std::filesystem::path& file, long long offset,
                const std::function<bool(long long)>& on_data);

bool split_url(const std::string& url, std::wstring& host, std::wstring& path);

// Status 0: no connection.
std::string get(const std::wstring& host, const std::wstring& path, int& status);

// Waits longer for the data than the API calls do.
std::string download(const std::wstring& host, const std::wstring& path, size_t limit, int& status);

std::string post_json(const std::wstring& host, const std::wstring& path, const std::string& body, int& status);

}  // namespace net
