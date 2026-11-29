#include "net.h"
#include <windows.h>
#include <winhttp.h>
#include <algorithm>
#include <vector>
#include "../core.h"
#include "version.h"

namespace net {

namespace {

constexpr size_t API_LIMIT = 1 << 20;
constexpr int API_DEADLINE_MS = 20000;        // a whole API call: name lookup, connect, answer
constexpr int DOWNLOAD_DEADLINE_MS = 600000;  // a whole download kept in memory (the list, a package, the launcher)
constexpr int DOWNLOAD_RECEIVE_MS = 60000;    // per read of a download to a file: a slow line still finishes it

// What is left of a deadline in milliseconds, 0 when it has passed.
int left(ULONGLONG deadline) {
    ULONGLONG now = GetTickCount64();
    return now >= deadline ? 0 : static_cast<int>((std::min)(deadline - now, 0x7fffffffULL));
}

}  // namespace

std::string request(const wchar_t* method, const std::wstring& host, int port, bool secure, const std::wstring& path,
                    const std::string& body, int& status, size_t limit, int deadline_ms) {
    ULONGLONG deadline = GetTickCount64() + static_cast<ULONGLONG>(deadline_ms);
    status = 0;
    std::string answer;
    std::wstring agent = L"ResurvariumLauncher/" LAUNCHER_VERSION_W;
    HINTERNET session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        return answer;
    }
    HINTERNET connection = WinHttpConnect(session, host.c_str(), static_cast<INTERNET_PORT>(port), 0);
    HINTERNET call = connection ? WinHttpOpenRequest(connection, method, path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                                     WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0)
                                : nullptr;
    const wchar_t* headers = body.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : L"Content-Type: application/json\r\n";
    DWORD headers_size = body.empty() ? 0 : (DWORD)-1L;
    // the name lookup, the connect and the send share half the deadline, the answer has what is left: each step's
    // timeout comes from the deadline, so the whole request never takes longer
    int step = (std::max)(1, left(deadline) / 6);
    bool sent = call && WinHttpSetTimeouts(call, step, step, step, step) &&
                WinHttpSendRequest(call, headers, headers_size, (LPVOID)body.data(), (DWORD)body.size(),
                                   (DWORD)body.size(), 0);
    if (sent && left(deadline) > 0 && WinHttpSetTimeouts(call, step, step, step, left(deadline)) &&
        WinHttpReceiveResponse(call, nullptr)) {
        DWORD code = 0;
        DWORD size = sizeof(code);
        WinHttpQueryHeaders(call, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX,
                            &code, &size, WINHTTP_NO_HEADER_INDEX);
        status = (int)code;
        DWORD available = 0;
        // a server that trickles its answer is cut off at the deadline: each read may take only what is left
        while (left(deadline) > 0 && WinHttpSetTimeouts(call, step, step, step, left(deadline)) &&
               WinHttpQueryDataAvailable(call, &available) && available && answer.size() <= limit) {
            std::string chunk(available, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(call, chunk.data(), available, &read) || !read) {
                break;
            }
            answer.append(chunk.data(), read);
        }
        if (left(deadline) == 0) {
            status = 0;  // cut off: whatever arrived is not the whole answer
            answer.clear();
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
    return request(L"GET", host, INTERNET_DEFAULT_HTTPS_PORT, true, path, "", status, API_LIMIT, API_DEADLINE_MS);
}

std::string download(const std::wstring& host, const std::wstring& path, size_t limit, int& status) {
    return request(L"GET", host, INTERNET_DEFAULT_HTTPS_PORT, true, path, "", status, limit, DOWNLOAD_DEADLINE_MS);
}

std::string post_json(const std::wstring& host, const std::wstring& path, const std::string& body, int& status) {
    return request(L"POST", host, INTERNET_DEFAULT_HTTPS_PORT, true, path, body, status, API_LIMIT, API_DEADLINE_MS);
}

}  // namespace net
