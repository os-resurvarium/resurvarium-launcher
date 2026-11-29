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

// One request with one overall deadline: the name lookup, the connect and the whole answer end by then (a server
// that trickles its answer is cut off: status 0). get, download and post_json use it on HTTPS port 443.
std::string request(const wchar_t* method, const std::wstring& host, int port, bool secure, const std::wstring& path,
                    const std::string& body, int& status, size_t limit, int deadline_ms);

// Status 0: no connection, or no whole answer within 20 s.
std::string get(const std::wstring& host, const std::wstring& path, int& status);

// Waits longer for the data than the API calls do (10 minutes in all).
std::string download(const std::wstring& host, const std::wstring& path, size_t limit, int& status);

std::string post_json(const std::wstring& host, const std::wstring& path, const std::string& body, int& status);

}  // namespace net
