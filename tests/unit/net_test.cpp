// One overall deadline per web request (src/app/net.h): a server on loopback that answers its headers and then
// trickles one byte at a time is cut off at the deadline. Plain HTTP on loopback only; no network.
#include <winsock2.h>
#include <ws2tcpip.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

#include "../../src/app/net.h"

namespace {

int failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failures += ok ? 0 : 1;
}

// Answers every request with a header that promises a megabyte, then one byte every 200 ms until stopped.
class Trickler {
  public:
    Trickler() {
        listener_ = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(listener_, reinterpret_cast<const sockaddr*>(&address), sizeof(address));
        listen(listener_, 4);
        int size = sizeof(address);
        getsockname(listener_, reinterpret_cast<sockaddr*>(&address), &size);
        port_ = ntohs(address.sin_port);
        thread_ = std::thread([this] { serve(); });
    }

    ~Trickler() {
        stop_ = true;
        closesocket(listener_);
        thread_.join();
    }

    int port() const { return port_; }

  private:
    void serve() {
        SOCKET client = accept(listener_, nullptr, nullptr);
        if (client == INVALID_SOCKET) {
            return;
        }
        char request[4096];
        recv(client, request, sizeof(request), 0);
        const std::string head = "HTTP/1.1 200 OK\r\nContent-Length: 1000000\r\nContent-Type: text/plain\r\n\r\n";
        send(client, head.data(), static_cast<int>(head.size()), 0);
        while (!stop_ && send(client, "x", 1, 0) == 1) {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        closesocket(client);
    }

    SOCKET listener_ = INVALID_SOCKET;
    int port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

}  // namespace

int main() {
    WSADATA started{};
    if (WSAStartup(MAKEWORD(2, 2), &started) != 0) {
        std::printf("FAIL Windows gave no sockets\n");
        return 1;
    }
    {
        Trickler server;
        int status = -1;
        auto begun = std::chrono::steady_clock::now();
        std::string answer = net::request(L"GET", L"127.0.0.1", server.port(), false, L"/launcher.json", "", status,
                                          1 << 20, 2000);
        auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begun);
        expect(took.count() < 3000 && status == 0 && answer.empty(),
               "a server that trickles its answer is cut off at the deadline (" + std::to_string(took.count()) +
                   " ms, status " + std::to_string(status) + ")");
    }
    WSACleanup();
    std::printf("%d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
