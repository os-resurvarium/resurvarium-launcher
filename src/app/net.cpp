#include "net.h"
#include <windows.h>
#include <winhttp.h>
#include <vector>
#include "../core.h"
#include "version.h"

namespace net {

namespace {

constexpr size_t API_LIMIT = 1 << 20;
constexpr int API_RECEIVE_MS = 8000;
constexpr int DOWNLOAD_RECEIVE_MS = 60000;  // per read: a slow line still finishes a package

std::string request(const wchar_t* method, const std::wstring& host, const std::wstring& path, const std::string& body,
                    int& status, size_t limit = API_LIMIT, int receive_ms = API_RECEIVE_MS) {
    status = 0;
    std::string answer;
    std::wstring agent = L"ResurvariumLauncher/" LAUNCHER_VERSION_W;
    HINTERNET session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        return answer;
    }
    WinHttpSetTimeouts(session, 5000, 5000, receive_ms, receive_ms);
    HINTERNET connection = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET call = connection ? WinHttpOpenRequest(connection, method, path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                                : nullptr;
    const wchar_t* headers = body.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : L"Content-Type: application/json\r\n";
    DWORD headers_size = body.empty() ? 0 : (DWORD)-1L;
    if (call &&
        WinHttpSendRequest(call, headers, headers_size, (LPVOID)body.data(), (DWORD)body.size(), (DWORD)body.size(), 0) &&
        WinHttpReceiveResponse(call, nullptr)) {
        DWORD code = 0;
        DWORD size = sizeof(code);
        WinHttpQueryHeaders(call, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &code, &size, WINHTTP_NO_HEADER_INDEX);
        status = (int)code;
        DWORD available = 0;
        while (WinHttpQueryDataAvailable(call, &available) && available && answer.size() <= limit) {
            std::string chunk(available, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(call, chunk.data(), available, &read) || !read) {
                break;
            }
            answer.append(chunk.data(), read);
        }
    }
    if (call) {
        WinHttpCloseHandle(call);
    }
    if (connection) {
        WinHttpCloseHandle(connection);
    }
    WinHttpCloseHandle(session);
    return answer;
}

}  // namespace

int download_to(const std::wstring& host, const std::wstring& path, const std::filesystem::path& file, long long offset,
                const std::function<bool(long long)>& on_data) {
    int status = 0;
    std::wstring agent = L"ResurvariumLauncher/" LAUNCHER_VERSION_W;
    HINTERNET session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        return status;
    }
    WinHttpSetTimeouts(session, 5000, 5000, DOWNLOAD_RECEIVE_MS, DOWNLOAD_RECEIVE_MS);
    HINTERNET connection = WinHttpConnect(session, host.c_str(), INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET call = connection ? WinHttpOpenRequest(connection, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                     WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                                : nullptr;
    std::wstring range = L"Range: bytes=" + std::to_wstring(offset) + L"-\r\n";
    const wchar_t* headers = offset > 0 ? range.c_str() : WINHTTP_NO_ADDITIONAL_HEADERS;
    if (call && WinHttpSendRequest(call, headers, offset > 0 ? (DWORD)-1L : 0, nullptr, 0, 0, 0) &&
        WinHttpReceiveResponse(call, nullptr)) {
        DWORD code = 0;
        DWORD size = sizeof(code);
        WinHttpQueryHeaders(call, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &code, &size, WINHTTP_NO_HEADER_INDEX);
        status = (int)code;
        // 206: the rest after `offset`; 200: the whole file (a host without ranges), so the file starts over
        bool resumed = status == 206 && offset > 0;
        HANDLE out = status == 200 || resumed
                         ? CreateFileW(file.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                       resumed ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr)
                         : INVALID_HANDLE_VALUE;
        if (out != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER end{};
            SetFilePointerEx(out, end, &end, FILE_END);
            long long written = end.QuadPart;
            std::vector<char> buffer(1 << 20);
            DWORD available = 0;
            bool going = on_data(written);
            while (going && WinHttpQueryDataAvailable(call, &available) && available) {
                DWORD read = 0;
                DWORD wrote = 0;
                DWORD wanted = available < buffer.size() ? available : (DWORD)buffer.size();
                if (!WinHttpReadData(call, buffer.data(), wanted, &read) || !read ||
                    !WriteFile(out, buffer.data(), read, &wrote, nullptr) || wrote != read) {
                    break;
                }
                written += read;
                going = on_data(written);
            }
            CloseHandle(out);
        }
    }
    if (call) {
        WinHttpCloseHandle(call);
    }
    if (connection) {
        WinHttpCloseHandle(connection);
    }
    WinHttpCloseHandle(session);
    return status;
}

bool split_url(const std::string& url, std::wstring& host, std::wstring& path) {
    if (url.rfind("https://", 0) != 0) {
        return false;
    }
    std::string rest = url.substr(8);
    size_t slash = rest.find('/');
    if (slash == std::string::npos || slash == 0) {
        return false;
    }
    host = core::widen(rest.substr(0, slash));
    path = core::widen(rest.substr(slash));
    return true;
}

std::string get(const std::wstring& host, const std::wstring& path, int& status) {
    return request(L"GET", host, path, "", status);
}

std::string download(const std::wstring& host, const std::wstring& path, size_t limit, int& status) {
    return request(L"GET", host, path, "", status, limit, DOWNLOAD_RECEIVE_MS);
}

std::string post_json(const std::wstring& host, const std::wstring& path, const std::string& body, int& status) {
    return request(L"POST", host, path, body, status);
}

}  // namespace net
