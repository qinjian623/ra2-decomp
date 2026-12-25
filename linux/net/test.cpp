// SPDX-License-Identifier: GPL-3.0-or-later
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <sys/select.h>
#include <unistd.h>
#include <vector>
#include <windows.h>
#ifdef __APPLE__
#undef htonl
#undef htons
#undef ntohl
#undef ntohs
#endif
#include <winsock.h>
#include <wsipx.h>
#include <wsnwlink.h>
#include <wtypesbase.h>
#include <nspapi.h>
#include "ipx_addresses.h"

extern "C" int WINAPI EnumProtocolsA(int *, void *, unsigned long *);

namespace {
using namespace std::chrono_literals;
struct Notice {
    SOCKET id;
    LPARAM event;
};

std::mutex lock;
std::condition_variable changed;
std::deque<Notice> notices;
HWND const target = reinterpret_cast<HWND>(&notices);
constexpr UINT message = WM_USER + 10;

bool next(SOCKET id, int event)
{
    std::unique_lock guard(lock);
    if (!changed.wait_for(guard, 2s, [] { return !notices.empty(); }))
        return false;
    auto notice = notices.front();
    notices.pop_front();
    return notice.id == id && WSAGETSELECTEVENT(notice.event) == event &&
           WSAGETSELECTERROR(notice.event) == 0;
}

bool idle()
{
    std::unique_lock guard(lock);
    return !changed.wait_for(guard, 8ms, [] { return !notices.empty(); });
}
} // namespace

// A test message queue records notifications emitted by the poll thread.
extern "C" BOOL WINAPI PostMessageA(HWND window, UINT msg, WPARAM id, LPARAM event)
{
    if (window != target || msg != message)
        return FALSE;
    std::lock_guard guard(lock);
    notices.push_back({id, event});
    changed.notify_all();
    return TRUE;
}

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "%d: %s (error %d)\n", __LINE__, #expr, WSAGetLastError()); return 1; } } while (false)

// Only net_test wraps the POSIX sendto symbol. The WinSock entry point and
// packet encoding run unchanged. Simulate routing errors on loopback without
// changing any system routes. Only the test's bound receiver can get a packet.
namespace {
struct Routes {
    std::vector<ULONG> attempts;
    bool all_down = false;
};
Routes *routes = nullptr;
}

#ifdef __APPLE__
namespace ra2::ipx {
int test_route(unsigned ip)
{
    if (!routes) return 0;
    routes->attempts.push_back(ip);
    if (ip == INADDR_LOOPBACK && !routes->all_down) return 0;
    return ip == INADDR_LOOPBACK + 1 ? ENETUNREACH : EHOSTUNREACH;
}
} // namespace ra2::ipx
#else
extern "C" ssize_t __real_sendto(int, const void *, size_t, int, const SOCKADDR *, socklen_t);
extern "C" ssize_t __wrap_sendto(int fd, const void *data, size_t len, int flags,
                                 const SOCKADDR *dest, socklen_t size)
{
    if (routes) {
        SOCKADDR_IN addr{};
        if (size == sizeof(addr)) std::memcpy(&addr, dest, sizeof(addr));
        ULONG ip = ntohl(addr.sin_addr.s_addr);
        routes->attempts.push_back(ip);
        if (addr.sin_family != AF_INET || ip != INADDR_LOOPBACK || routes->all_down) {
            errno = ip == INADDR_LOOPBACK + 1 ? ENETUNREACH : EHOSTUNREACH;
            return -1;
        }
    }
    return __real_sendto(fd, data, len, flags, dest, size);
}
#endif

static int broadcast_routes()
{
    setenv("RA2_IPX_LOCAL", "127.0.0.4", 1);
    setenv("RA2_IPX_PEERS", "127.0.0.2,127.0.0.1,127.0.0.3", 1);
    WSADATA data{};
    CHECK(!WSAStartup(MAKEWORD(1, 1), &data));
    SOCKET sender = socket(AF_IPX, SOCK_DGRAM, NSPROTO_IPX);
    SOCKET receiver = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    CHECK(sender != INVALID_SOCKET && receiver != INVALID_SOCKET);
    int yes = 1;
    CHECK(!setsockopt(sender, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<char *>(&yes), sizeof(yes)));
    SOCKADDR_IN local{};
    local.sin_family = AF_INET;
    auto addr = reinterpret_cast<SOCKADDR *>(&local);
    int size = sizeof(local);
    CHECK(!bind(receiver, addr, size) && !getsockname(receiver, addr, &size));
    CHECK(!WSAAsyncSelect(receiver, target, message, FD_READ));
    SOCKADDR_IPX to{};
    to.sa_family = AF_IPX;
    to.sa_socket = local.sin_port;
    std::memset(to.sa_nodenum, 0xff, 6);
    auto send_packet = [&] { return sendto(sender, "lan", 3, 0, reinterpret_cast<SOCKADDR *>(&to), sizeof(to)); };
    const std::vector<ULONG> peers{INADDR_LOOPBACK + 1, INADDR_LOOPBACK, INADDR_LOOPBACK + 2};
    Routes test;
    routes = &test;
    CHECK(send_packet() == 3 && test.attempts == peers);
    CHECK(next(receiver, FD_READ));
    char buffer[64];
    CHECK(recvfrom(receiver, buffer, sizeof(buffer), 0, nullptr, nullptr) == 33);
    CHECK(!std::memcmp(buffer + 30, "lan", 3));

    test.attempts.clear();
    test.all_down = true;
    CHECK(send_packet() == SOCKET_ERROR && WSAGetLastError() == WSAENETUNREACH);
    CHECK(test.attempts == peers);
    test.attempts.clear();
    to.sa_nodenum[0] = 0x02;
    to.sa_nodenum[1] = 0x52;
    ULONG ip = htonl(INADDR_LOOPBACK + 2);
    std::memcpy(to.sa_nodenum + 2, &ip, 4);
    CHECK(send_packet() == SOCKET_ERROR && WSAGetLastError() == WSAEHOSTUNREACH);
    CHECK(test.attempts.size() == 1 && test.attempts.front() == INADDR_LOOPBACK + 2);
    to.sa_nodenum[5] = 5; // Not a configured peer. Never reach POSIX sendto.
    CHECK(send_packet() == SOCKET_ERROR && WSAGetLastError() == WSAEHOSTUNREACH);
    CHECK(test.attempts.size() == 1);
    routes = nullptr;
    CHECK(!closesocket(sender) && !closesocket(receiver) && !WSACleanup());
    unsetenv("RA2_IPX_LOCAL");
    unsetenv("RA2_IPX_PEERS");
    return 0;
}

int main()
{
    unsetenv("RA2_IPX_LOCAL");
    unsetenv("RA2_IPX_PEERS");
    using ra2::ipx::AddressIssue;
    using ra2::ipx::check_addresses;
    // The menu validates both fields without starting WinSock.
    const char* here = "127.82.99.1";
    const char* peers = "127.82.99.2,127.82.99.3,127.82.99.4,127.82.99.5,127.82.99.6,127.82.99.7,127.82.99.8";
    CHECK(check_addresses(here, peers) == AddressIssue::none);
    CHECK(check_addresses(here, (std::string(peers) + ",127.82.99.9").c_str()) == AddressIssue::limit);
    CHECK(check_addresses(nullptr, nullptr) == AddressIssue::local);
    CHECK(check_addresses("127.82.99.0", peers) == AddressIssue::local);
    CHECK(check_addresses(here, nullptr) == AddressIssue::peers);
    CHECK(check_addresses(here, "127.82.99.255") == AddressIssue::peers);
    CHECK(check_addresses(here, "127.82.99.2,") == AddressIssue::peers);
    CHECK(check_addresses(here, here) == AddressIssue::duplicate);
    CHECK(check_addresses(here, "127.82.99.2,127.82.99.2") == AddressIssue::duplicate);
    CHECK(!ClearCommError(nullptr, nullptr, nullptr) && GetLastError() == ERROR_INVALID_HANDLE);
    CHECK(!GetOverlappedResult(nullptr, nullptr, nullptr, FALSE) && GetLastError() == ERROR_INVALID_HANDLE);
    CHECK(socket(AF_INET, SOCK_DGRAM, 0) == INVALID_SOCKET && WSAGetLastError() == WSANOTINITIALISED);
    WSADATA data{};
    CHECK(WSAStartup(MAKEWORD(1, 1), &data) == 0 && data.wVersion == MAKEWORD(1, 1));
    CHECK(WSAStartup(MAKEWORD(1, 1), &data) == 0 && WSACleanup() == 0);
    CHECK(socket(AF_IPX, SOCK_DGRAM, NSPROTO_SPX) == INVALID_SOCKET && WSAGetLastError() == WSAEPROTONOSUPPORT);
    CHECK(socket(AF_INET, SOCK_STREAM, 0) == INVALID_SOCKET && WSAGetLastError() == WSAESOCKTNOSUPPORT);
    int protocols[] = {IPPROTO_UDP, 1000, 0};
    alignas(PROTOCOL_INFOA) char info[256];
    unsigned long available = 0;
    CHECK(EnumProtocolsA(protocols, nullptr, &available) == SOCKET_ERROR && available <= sizeof(info));
    CHECK(EnumProtocolsA(protocols, info, &available) == 2);
    auto udp = reinterpret_cast<PROTOCOL_INFOA *>(info);
    CHECK(udp->iProtocol == IPPROTO_UDP && udp->dwMessageSize == 65507);
    CHECK(udp[1].iProtocol == NSPROTO_IPX && udp[1].iAddressFamily == AF_IPX);
    CHECK(udp[1].dwServiceFlags & XP_SUPPORTS_BROADCAST);
    CHECK(EnumProtocolsA(protocols + 1, info, &available) == 1 && udp->iProtocol == NSPROTO_IPX);
    CHECK(EnumProtocolsA(protocols + 2, info, &available) == 0);

    char hostname[256];
    CHECK(!gethostname(hostname, sizeof(hostname)));
    HOSTENT *host = gethostbyname(hostname);
    CHECK(host && host->h_length == 4 && !host->h_addr_list[1]);
    IN_ADDR loop;
    std::memcpy(&loop, host->h_addr_list[0], sizeof(loop));
    CHECK(ntohl(loop.s_addr) == INADDR_LOOPBACK && !std::strcmp(inet_ntoa(loop), "127.0.0.1"));
    CHECK(ntohs(htons(0x1234)) == 0x1234 && ntohl(htonl(0x12345678)) == 0x12345678);
    CHECK(gethostbyname("localhost") && gethostbyname("127.0.0.1"));
    CHECK(!gethostbyname("unknown.invalid") && WSAGetLastError() == WSAHOST_NOT_FOUND);

    SOCKET receiver = socket(AF_INET, SOCK_DGRAM, 0);
    SOCKET sender = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    CHECK(receiver != INVALID_SOCKET && sender != INVALID_SOCKET);
    SOCKADDR_IN local{};
    local.sin_family = AF_INET;
    auto addr = reinterpret_cast<SOCKADDR *>(&local);
    int length = sizeof(local);
    CHECK(getsockname(receiver, addr, &length) == SOCKET_ERROR && WSAGetLastError() == WSAEINVAL);
    CHECK(bind(receiver, addr, length) == 0);
    CHECK(bind(receiver, addr, length) == SOCKET_ERROR && WSAGetLastError() == WSAEINVAL);
    CHECK(getsockname(receiver, addr, &length) == 0 && length == sizeof(local));
    CHECK(local.sin_port != 0 && local.sin_addr.s_addr == loop.s_addr);
    CHECK(bind(sender, addr, length) == SOCKET_ERROR && WSAGetLastError() == WSAEADDRINUSE);
    LINGER linger_option{1, 2};
    CHECK(setsockopt(receiver, SOL_SOCKET, SO_LINGER, reinterpret_cast<char *>(&linger_option), sizeof(linger_option)) == 0);
    linger_option = {};
    int bytes = sizeof(linger_option);
    CHECK(getsockopt(receiver, SOL_SOCKET, SO_LINGER, reinterpret_cast<char *>(&linger_option), &bytes) == 0);
    CHECK(linger_option.l_onoff && linger_option.l_linger == 2);
    int value = 16384;
    bytes = sizeof(value);
    auto opt = reinterpret_cast<char *>(&value);
    CHECK(!setsockopt(receiver, SOL_SOCKET, SO_RCVBUF, opt, bytes));
    CHECK(!getsockopt(receiver, SOL_SOCKET, SO_RCVBUF, opt, &bytes) && value >= 16384);
    CHECK(!getsockopt(receiver, SOL_SOCKET, SO_ERROR, opt, &bytes) && value == 0);
    CHECK(!setsockopt(receiver, SOL_SOCKET, SO_ERROR, opt, bytes));

    CHECK(!WSAAsyncSelect(receiver, target, message, FD_READ | FD_WRITE));
    CHECK(next(receiver, FD_WRITE) && idle());
    char buffer[64];
    CHECK(recvfrom(receiver, buffer, sizeof(buffer), 0, nullptr, nullptr) == SOCKET_ERROR);
    CHECK(WSAGetLastError() == WSAEWOULDBLOCK);
    CHECK(sendto(sender, "one", 3, 0, addr, length) == 3);
    CHECK(sendto(sender, "two", 3, 0, addr, length) == 3);
    CHECK(next(receiver, FD_READ) && idle());
    SOCKADDR_IN peer{};
    auto from = reinterpret_cast<SOCKADDR *>(&peer);
    CHECK(recvfrom(receiver, buffer, sizeof(buffer), 0, from, &length) == 3);
    CHECK(!std::memcmp(buffer, "one", 3) && peer.sin_addr.s_addr == loop.s_addr && peer.sin_port);
    CHECK(next(receiver, FD_READ));
    CHECK(recvfrom(receiver, buffer, sizeof(buffer), MSG_PEEK, nullptr, nullptr) == 3);
    CHECK(!std::memcmp(buffer, "two", 3) && next(receiver, FD_READ));
    CHECK(recvfrom(receiver, buffer, 2, 0, nullptr, nullptr) == SOCKET_ERROR);
    CHECK(WSAGetLastError() == WSAEMSGSIZE && !std::memcmp(buffer, "tw", 2));
    CHECK(!WSAAsyncSelect(receiver, target, 0, 0));
    CHECK(sendto(sender, "last", 4, 0, addr, length) == 4 && idle());
    CHECK(recvfrom(receiver, buffer, sizeof(buffer), 0, nullptr, nullptr) == 4);
    CHECK(!std::memcmp(buffer, "last", 4));
    CHECK(closesocket(receiver) == 0 && closesocket(receiver) == SOCKET_ERROR);
    CHECK(WSAGetLastError() == WSAENOTSOCK);
    CHECK(WSACleanup() == 0 && closesocket(sender) == SOCKET_ERROR);
    CHECK(WSAGetLastError() == WSANOTINITIALISED);
    CHECK(WSAStartup(MAKEWORD(1, 1), &data) == 0);
    CHECK(closesocket(sender) == SOCKET_ERROR && WSAGetLastError() == WSAENOTSOCK);

    // A player may host the next match on the same port while the receiver
    // is still waiting for data. Try close, cancel+close and full cleanup.
    for (int attempt = 0; attempt < 12; ++attempt) {
        SOCKET first = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        CHECK(first != INVALID_SOCKET && !bind(first, addr, sizeof(local)));
        CHECK(!WSAAsyncSelect(first, target, message, FD_READ | FD_WRITE));
        CHECK(next(first, FD_WRITE) && idle());
        if (attempt % 3 == 2) {
            CHECK(!WSACleanup());
            CHECK(!WSAStartup(MAKEWORD(1, 1), &data));
        } else {
            if (attempt % 3 == 1) CHECK(!WSAAsyncSelect(first, target, 0, 0));
            CHECK(!closesocket(first));
        }
        SOCKET again = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        CHECK(again != INVALID_SOCKET && !bind(again, addr, sizeof(local)));
        CHECK(!closesocket(again));
    }
    CHECK(WSACleanup() == 0);

    // Invalid or incomplete peer lists must fail closed without sending data.
    CHECK(!WSAStartup(MAKEWORD(1, 1), &data));
    for (auto *dest : {"", "127.0.0.1", "invalid", "192.168.0.2", "127.0.0.2,127.0.0.2"}) {
        setenv("RA2_IPX_LOCAL", "127.0.0.1", 1);
        setenv("RA2_IPX_PEERS", dest, 1);
        CHECK(socket(AF_IPX, SOCK_DGRAM, NSPROTO_IPX) == INVALID_SOCKET && WSAGetLastError() == WSAEINVAL);
    }
    unsetenv("RA2_IPX_LOCAL");
    unsetenv("RA2_IPX_PEERS");
    sender = socket(AF_IPX, SOCK_DGRAM, NSPROTO_IPX);
    receiver = socket(AF_NS, SOCK_DGRAM, 0);
    CHECK(sender != INVALID_SOCKET && receiver != INVALID_SOCKET);
    SOCKADDR_IPX recipient{};
    recipient.sa_family = AF_IPX;
    auto destination = reinterpret_cast<SOCKADDR *>(&recipient);
    int ipx_size = sizeof(recipient);
    CHECK(!bind(receiver, destination, ipx_size));
    CHECK(!getsockname(receiver, destination, &ipx_size) && recipient.sa_socket);
    IPX_ADDRESS_DATA card{};
    bytes = sizeof(card);
    CHECK(!getsockopt(sender, NSPROTO_IPX, IPX_ADDRESS, reinterpret_cast<char *>(&card), &bytes));
    CHECK(card.status && !std::memcmp(card.nodenum, recipient.sa_nodenum, 6));
    CHECK(!std::memcmp(card.netnum, recipient.sa_netnum, 4));
    card.adapternum = 1;
    CHECK(getsockopt(sender, NSPROTO_IPX, IPX_ADDRESS, reinterpret_cast<char *>(&card), &bytes) == SOCKET_ERROR);
    CHECK(WSAGetLastError() == WSAEINVAL);
    value = 4;
    CHECK(!setsockopt(receiver, NSPROTO_IPX, IPX_FILTERPTYPE, opt, sizeof(value)));
    CHECK(sendto(sender, "type zero", 9, 0, destination, ipx_size) == 9);
    CHECK(!setsockopt(sender, NSPROTO_IPX, IPX_PTYPE, opt, sizeof(value)));
    CHECK(!WSAAsyncSelect(receiver, target, message, FD_READ));
    CHECK(sendto(sender, "IPX", 3, 0, destination, ipx_size) == 3);
    CHECK(next(receiver, FD_READ));
    SOCKADDR_IPX source{};
    from = reinterpret_cast<SOCKADDR *>(&source);
    CHECK(recvfrom(receiver, buffer, 3, MSG_PEEK, from, &ipx_size) == 3 && !std::memcmp(buffer, "IPX", 3));
    CHECK(source.sa_family == AF_IPX && source.sa_socket && source.sa_socket != recipient.sa_socket);
    CHECK(!std::memcmp(card.nodenum, source.sa_nodenum, 6) && next(receiver, FD_READ));
    CHECK(recvfrom(receiver, buffer, 1, 0, nullptr, nullptr) == SOCKET_ERROR);
    CHECK(WSAGetLastError() == WSAEMSGSIZE && buffer[0] == 'I');
    CHECK(recvfrom(receiver, buffer, 1, 0, nullptr, nullptr) == SOCKET_ERROR);
    CHECK(WSAGetLastError() == WSAEWOULDBLOCK);
    std::memset(recipient.sa_nodenum, 0xff, 6);
    CHECK(sendto(sender, "test", 4, 0, destination, ipx_size) == SOCKET_ERROR && WSAGetLastError() == WSAEACCES);
    CHECK(!closesocket(sender) && !closesocket(receiver));
    CHECK(!WSACleanup());
    CHECK(!broadcast_routes());
}
