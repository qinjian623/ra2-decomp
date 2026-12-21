// SPDX-License-Identifier: GPL-3.0-or-later
#include <arpa/inet.h>
#include <array>
#include <cerrno>
#include <cstring>
#include <mutex>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <system_error>
#include <thread>
#include <unistd.h>

// Use the Wine headers only for the Win32 ABI. The two sets of constants,
// linger structures and hostent layouts are different even on i386.
#define USE_WS_PREFIX
#include <windows.h>
#include <winsock.h>
#include <wtypesbase.h>
#include <nspapi.h>
#include "ipx_udp.h"

namespace {
constexpr int max_udp = 65507;
constexpr int capacity = 64;

int win_error(int error)
{
    switch (error) {
    case 0: return 0;
    case EAGAIN: return WSAEWOULDBLOCK;
    case EINTR: return WSAEINTR;
    case EACCES:
    case EPERM: return WSAEACCES;
    case EFAULT: return WSAEFAULT;
    case EADDRINUSE: return WSAEADDRINUSE;
    case EADDRNOTAVAIL: return WSAEADDRNOTAVAIL;
    case EAFNOSUPPORT: return WSAEAFNOSUPPORT;
    case EPROTONOSUPPORT: return WSAEPROTONOSUPPORT;
    case ENOPROTOOPT: return WSAENOPROTOOPT;
    case EOPNOTSUPP: return WSAEOPNOTSUPP;
    case EMSGSIZE: return WSAEMSGSIZE;
    case ENFILE:
    case EMFILE: return WSAEMFILE;
    case EBADF:
    case ENOTSOCK: return WSAENOTSOCK;
    case ENOBUFS:
    case ENOMEM: return WSAENOBUFS;
    case ECONNREFUSED: return WSAECONNREFUSED;
    case ECONNRESET: return WSAECONNRESET;
    case ENETUNREACH: return WSAENETUNREACH;
    case EHOSTUNREACH: return WSAEHOSTUNREACH;
    case ETIMEDOUT: return WSAETIMEDOUT;
    default: return WSAEINVAL;
    }
}

int fail(int error)
{
    SetLastError(error);
    return SOCKET_ERROR;
}

struct Udp {
    SOCKET id = 0;
    int fd = -1;
    bool bound = false;
    ra2::ipx::Socket ipx;
    HWND window = nullptr;
    UINT message = 0;
    LONG events = 0, armed = 0;

    int bind_local(uint16_t port)
    {
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = port;
        if (::bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0)
            return fail(win_error(errno));
        bound = true;
        return 0;
    }
};

struct Network {
    std::mutex lock;
    std::mutex polling;
    unsigned users = 0;
    ra2::ipx::Network ipx;
    std::array<Udp, capacity> ports{};
    SOCKET serial = 0;
    std::thread worker;
    int wake = -1;
    bool stopping = false;

    ~Network()
    {
        {
            std::lock_guard guard(lock);
            stopping = true;
            notify();
        }
        if (worker.joinable())
            worker.join();
        if (wake >= 0)
            close(wake);
        for (auto &p : ports)
            if (p.fd >= 0)
                close(p.fd);
    }

    Udp *find(SOCKET id)
    {
        for (auto &p : ports)
            if (p.fd >= 0 && p.id == id)
                return &p;
        return nullptr;
    }

    Udp *require(SOCKET id)
    {
        if (auto *p = find(id))
            return p;
        fail(users ? WSAENOTSOCK : WSANOTINITIALISED);
        return nullptr;
    }

    void notify()
    {
        if (wake >= 0) {
            eventfd_t one = 1;
            while (eventfd_write(wake, one) < 0 && errno == EINTR) {}
        }
    }

    // Called with lock held. On Linux a blocked poll can keep a socket
    // bound after close(). Wake that poll and let it drop its references
    // before returning the port to a new match. No new poll can start
    // until the caller has removed the descriptor and released lock.
    void interrupt_poll()
    {
        if (wake < 0) return;
        notify();
        std::lock_guard done(polling);
    }

    void rearm(Udp &p, LONG events)
    {
        p.armed |= p.events & events;
        if (p.armed)
            notify();
    }

    // One FD_READ notification per receive call. FD_WRITE is sent once on
    // registration and then only after sendto returns WSAEWOULDBLOCK.
    void poll_sockets()
    {
        std::array<pollfd, capacity + 1> fds{};
        std::array<SOCKET, capacity + 1> ids{};
        std::unique_lock guard(lock);
        while (!stopping) {
            unsigned n = 1;
            fds[0] = {wake, POLLIN, 0};
            for (const Udp &p : ports) {
                if (!p.armed)
                    continue;
                short mask = 0;
                if (p.armed & FD_READ) mask |= POLLIN;
                if (p.armed & FD_WRITE) mask |= POLLOUT;
                fds[n] = {p.fd, mask, 0};
                ids[n++] = p.id;
            }
            int result;
            {
                std::lock_guard active(polling);
                guard.unlock();
                result = poll(fds.data(), n, -1);
            }
            // Release polling before taking lock again. A closing socket
            // can be waiting in interrupt_poll() while holding lock.
            guard.lock();
            if (result < 0)
                continue;
            if (fds[0].revents) {
                eventfd_t count;
                while (eventfd_read(wake, &count) < 0 && errno == EINTR) {}
                continue;
            }
            for (unsigned i = 1; i < n; ++i) {
                auto *p = find(ids[i]);
                if (!p || !fds[i].revents)
                    continue;
                int error = 0;
                if (fds[i].revents & POLLERR) {
                    socklen_t length = sizeof(error);
                    if (::getsockopt(p->fd, SOL_SOCKET, SO_ERROR, &error, &length) != 0)
                        error = errno;
                }
                LONG event = 0;
                if ((p->armed & FD_READ) && ((fds[i].revents & POLLIN) || error))
                    event = FD_READ;
                else if ((p->armed & FD_WRITE) && ((fds[i].revents & POLLOUT) || error))
                    event = FD_WRITE;
                if (!event)
                    continue;
                p->armed &= ~event;
                HWND window = p->window;
                UINT msg = p->message;
                guard.unlock();
                PostMessageA(window, msg, ids[i], WSAMAKESELECTREPLY(event, win_error(error)));
                guard.lock();
            }
        }
    }

    bool monitor()
    {
        if (worker.joinable())
            return true;
        wake = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        if (wake < 0)
            return false;
        try {
            worker = std::thread(&Network::poll_sockets, this);
            return true;
        } catch (const std::system_error &) {
        } catch (const std::bad_alloc &) {
        }
        close(wake);
        wake = -1;
        return false;
    }
};

Network &net()
{
    static Network network;
    return network;
}

// Only the local loopback endpoint is available. A wildcard bind from the
// game is confined to this same endpoint, including implicit UDP binds.
int local_port(const SOCKADDR *addr, int length, bool bind)
{
    if (!addr || length < int(sizeof(SOCKADDR_IN)))
        return fail(WSAEFAULT);
    SOCKADDR_IN in;
    std::memcpy(&in, addr, sizeof(in));
    if (in.sin_family != WS_AF_INET)
        return fail(WSAEAFNOSUPPORT);
    if (in.sin_addr.WS_s_addr != htonl(INADDR_LOOPBACK) && !(bind && !in.sin_addr.WS_s_addr))
        return fail(bind ? WSAEADDRNOTAVAIL : WSAENETUNREACH);
    return in.sin_port;
}

void save_address(SOCKADDR *out, int *length, const sockaddr_in &from)
{
    SOCKADDR_IN result{};
    result.sin_family = WS_AF_INET;
    result.sin_port = from.sin_port;
    result.sin_addr.WS_s_addr = from.sin_addr.s_addr;
    std::memcpy(out, &result, sizeof(result));
    *length = sizeof(result);
}

int option(int name)
{
    switch (name) {
    case WS_SO_LINGER: return SO_LINGER;
    case WS_SO_ERROR: return SO_ERROR;
    case WS_SO_RCVBUF: return SO_RCVBUF;
    case WS_SO_SNDBUF: return SO_SNDBUF;
    case WS_SO_REUSEADDR: return SO_REUSEADDR;
    case WS_SO_BROADCAST: return SO_BROADCAST;
    default: return -1;
    }
}
} // namespace

ra2::ipx::AddressIssue ra2::ipx::check_addresses(const char* local, const char* peers)
{
    return Network{}.configure(local, peers);
}

extern "C" {
int WINAPI WSAGetLastError() { return static_cast<int>(GetLastError()); }
void WINAPI WSASetLastError(int value) { SetLastError(value); }

int WINAPI WSAStartup(WORD version, LPWSADATA data)
{
    if (!data)
        return WSAEFAULT;
    if (LOBYTE(version) != 1 || HIBYTE(version) > 1)
        return WSAVERNOTSUPPORTED;
    auto &n = net();
    std::lock_guard guard(n.lock);
    *data = {};
    data->wVersion = version;
    data->wHighVersion = MAKEWORD(1, 1);
    data->iMaxSockets = capacity;
    data->iMaxUdpDg = max_udp;
    std::strcpy(data->szDescription, "Linux UDP loopback and IPX over UDP");
    std::strcpy(data->szSystemStatus, "Running");
    ++n.users;
    return 0;
}

int WINAPI WSACleanup()
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    if (!n.users)
        return fail(WSANOTINITIALISED);
    if (!--n.users) {
        n.interrupt_poll();
        for (auto &p : n.ports) {
            if (p.fd >= 0)
                close(p.fd);
            p = {};
        }
        n.ipx.reset();
    }
    return 0;
}

int WINAPI EnumProtocolsA(int *list, void *buffer, unsigned long *size)
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    if (!n.users)
        return fail(WSANOTINITIALISED);
    if (!size)
        return fail(WSAEFAULT);
    auto requested = [list](int protocol) {
        if (!list) return true;
        for (auto *entry = list; *entry; ++entry)
            if (*entry == protocol) return true;
        return false;
    };
    constexpr char udp[] = "UDP/IP (loopback)";
    constexpr char ipx[] = "IPX over UDP";
    bool have_udp = requested(WS_IPPROTO_UDP), have_ipx = requested(WS_NSPROTO_IPX);
    int count = int(have_udp) + int(have_ipx);
    unsigned long available = *size;
    *size = count * sizeof(PROTOCOL_INFOA) + (have_udp ? sizeof(udp) : 0) + (have_ipx ? sizeof(ipx) : 0);
    if (!count) return 0;
    if (!buffer || available < *size) return fail(WSAENOBUFS);
    char *info = static_cast<char *>(buffer);
    char *text = info + count * sizeof(PROTOCOL_INFOA);
    auto append = [&](int family, int protocol, int addrsize, DWORD limit, const char *name) {
        DWORD flags = XP_CONNECTIONLESS | XP_MESSAGE_ORIENTED;
        if (family == WS_AF_IPX) flags |= XP_SUPPORTS_BROADCAST;
        PROTOCOL_INFOA entry{flags, family, addrsize,
                             addrsize, WS_SOCK_DGRAM, protocol, limit, text};
        std::memcpy(info, &entry, sizeof(entry));
        info += sizeof(entry);
        size_t length = std::strlen(name) + 1;
        std::memcpy(text, name, length);
        text += length;
    };
    if (have_udp) append(WS_AF_INET, WS_IPPROTO_UDP, sizeof(SOCKADDR_IN), max_udp, udp);
    if (have_ipx) append(WS_AF_IPX, WS_NSPROTO_IPX, sizeof(SOCKADDR_IPX), ra2::ipx::max_data, ipx);
    return count;
}

SOCKET WINAPI ra2_socket(int family, int type, int protocol)
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    if (!n.users)
        return fail(WSANOTINITIALISED);
    bool ipx = family == WS_AF_IPX;
    if (!ipx && family != WS_AF_INET)
        return fail(WSAEAFNOSUPPORT);
    if (type != WS_SOCK_DGRAM)
        return fail(WSAESOCKTNOSUPPORT);
    if (protocol && protocol != (ipx ? WS_NSPROTO_IPX : WS_IPPROTO_UDP))
        return fail(WSAEPROTONOSUPPORT);
    for (auto &p : n.ports) {
        if (p.fd >= 0)
            continue;
        if (ipx && n.ipx.start() < 0) return fail(win_error(errno));
        p.fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (p.fd < 0)
            return fail(win_error(errno));
        do {
            ++n.serial;
        } while (!n.serial || n.serial == INVALID_SOCKET || n.find(n.serial));
        p.id = n.serial;
        p.ipx.enabled = ipx;
        return p.id;
    }
    return fail(WSAEMFILE);
}

int WINAPI closesocket(SOCKET id)
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    auto *p = n.require(id);
    if (!p)
        return SOCKET_ERROR;
    n.interrupt_poll();
    int result = close(p->fd);
    int error = errno;
    *p = {};
    return result ? fail(win_error(error)) : 0;
}

int WINAPI ra2_bind(SOCKET id, const SOCKADDR *addr, int len)
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    auto *p = n.require(id);
    if (!p)
        return SOCKET_ERROR;
    if (p->bound) return fail(WSAEINVAL);
    if (p->ipx.enabled) {
        if (!addr || len < int(sizeof(SOCKADDR_IPX))) return fail(WSAEFAULT);
        SOCKADDR_IPX requested;
        std::memcpy(&requested, addr, sizeof(requested));
        if (requested.sa_family != WS_AF_IPX) return fail(WSAEAFNOSUPPORT);
        if (p->ipx.bind(p->fd, n.ipx, requested) < 0) return fail(win_error(errno));
        p->bound = true;
        return 0;
    }
    int port = local_port(addr, len, true);
    return port < 0 ? SOCKET_ERROR : p->bind_local(port);
}

int WINAPI ra2_getsockname(SOCKET id, SOCKADDR *addr, int *len)
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    auto *p = n.require(id);
    if (!p)
        return SOCKET_ERROR;
    if (!p->bound) return fail(WSAEINVAL);
    if (p->ipx.enabled) {
        if (!addr || !len || *len < int(sizeof(SOCKADDR_IPX))) return fail(WSAEFAULT);
        ra2::ipx::save_address(addr, len, p->ipx.source);
        return 0;
    }
    if (!addr || !len || *len < int(sizeof(SOCKADDR_IN)))
        return fail(WSAEFAULT);
    sockaddr_in from{};
    socklen_t size = sizeof(from);
    if (::getsockname(p->fd, reinterpret_cast<sockaddr *>(&from), &size))
        return fail(win_error(errno));
    save_address(addr, len, from);
    return 0;
}

int WINAPI WSAAsyncSelect(SOCKET id, HWND hwnd, UINT message, LONG events)
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    auto *p = n.require(id);
    if (!p)
        return SOCKET_ERROR;
    if (events & ~(FD_READ | FD_WRITE))
        return fail(WSAEOPNOTSUPP);
    if (events && (!hwnd || !message))
        return fail(WSAEINVAL);
    if (events && !n.monitor())
        return fail(WSAENOBUFS);
    p->window = hwnd;
    p->message = message;
    p->events = p->armed = events;
    n.notify();
    return 0;
}

int WINAPI ra2_sendto(SOCKET id, const char *data, int len, int flags, const SOCKADDR *to, int size)
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    auto *p = n.require(id);
    if (!p)
        return SOCKET_ERROR;
    if (flags)
        return fail(WSAEOPNOTSUPP);
    if ((!data && len) || len < 0)
        return fail(WSAEFAULT);
    int sent;
    if (p->ipx.enabled) {
        if (!to || size < int(sizeof(SOCKADDR_IPX))) return fail(WSAEFAULT);
        SOCKADDR_IPX dest;
        std::memcpy(&dest, to, sizeof(dest));
        if (dest.sa_family != WS_AF_IPX) return fail(WSAEAFNOSUPPORT);
        if (!p->bound && p->ipx.bind(p->fd, n.ipx, {}) < 0) return fail(win_error(errno));
        p->bound = true;
        sent = p->ipx.send(p->fd, n.ipx, data, len, dest);
    } else {
        int port = local_port(to, size, false);
        if (port < 0 || (!p->bound && p->bind_local(0) < 0)) return SOCKET_ERROR;
        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        dst.sin_port = port;
        dst.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sent = ::sendto(p->fd, data, len, MSG_NOSIGNAL, reinterpret_cast<sockaddr *>(&dst), sizeof(dst));
    }
    if (sent >= 0)
        return sent;
    int error = win_error(errno);
    if (error == WSAEWOULDBLOCK)
        n.rearm(*p, FD_WRITE);
    return fail(error);
}

int WINAPI ra2_recvfrom(SOCKET id, char *data, int len, int flags, SOCKADDR *from, int *size)
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    auto *p = n.require(id);
    if (!p)
        return SOCKET_ERROR;
    if (flags & ~WS_MSG_PEEK)
        return fail(WSAEOPNOTSUPP);
    const int addr_size = p->ipx.enabled ? sizeof(SOCKADDR_IPX) : sizeof(SOCKADDR_IN);
    if ((!data && len) || len < 0 || (from && (!size || *size < addr_size)))
        return fail(WSAEFAULT);
    if (!p->bound) return fail(WSAEINVAL);
    sockaddr_in src{};
    socklen_t addrlen = sizeof(src);
    int received = p->ipx.enabled
        ? p->ipx.receive(p->fd, n.ipx, data, len, flags != 0, from, size)
        : ::recvfrom(p->fd, data, len, MSG_TRUNC | (flags ? MSG_PEEK : 0),
                     reinterpret_cast<sockaddr *>(&src), &addrlen);
    int error = errno;
    n.rearm(*p, FD_READ);
    if (received < 0)
        return fail(win_error(error));
    if (from && !p->ipx.enabled)
        save_address(from, size, src);
    return received > len ? fail(WSAEMSGSIZE) : received;
}

int WINAPI ra2_setsockopt(SOCKET id, int level, int name, const char *value, int len)
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    auto *p = n.require(id);
    if (!p)
        return SOCKET_ERROR;
    if (p->ipx.enabled && (level == WS_NSPROTO_IPX || (level == WS_SOL_SOCKET && name == WS_SO_BROADCAST))) {
        if (level == WS_NSPROTO_IPX && name == WS_IPX_STOPFILTERPTYPE) {
            p->ipx.filter = -1;
            return 0;
        }
        if (!value || len < int(sizeof(int))) return fail(WSAEFAULT);
        int number;
        std::memcpy(&number, value, sizeof(number));
        if (level == WS_SOL_SOCKET) {
            p->ipx.can_broadcast = number != 0;
        } else {
            if (number < 0 || number > 255) return fail(WSAEINVAL);
            if (name == WS_IPX_PTYPE) p->ipx.type = number;
            else if (name == WS_IPX_FILTERPTYPE) p->ipx.filter = number;
            else return fail(WSAENOPROTOOPT);
        }
        return 0;
    }
    int key = option(name);
    if (level != WS_SOL_SOCKET || key < 0)
        return fail(WSAENOPROTOOPT);
    if (!value || len < int(sizeof(int)))
        return fail(WSAEFAULT);
    int number;
    std::memcpy(&number, value, sizeof(number));
    linger linux_linger;
    if (key == SO_LINGER) {
        LINGER win;
        std::memcpy(&win, value, sizeof(win));
        linux_linger = {win.l_onoff, win.l_linger};
    } else if (key == SO_ERROR) {
        // WinsockInterfaceClass clears the last UDP error by writing zero.
        if (number)
            return fail(WSAEINVAL);
        socklen_t size = sizeof(number);
        return ::getsockopt(p->fd, SOL_SOCKET, key, &number, &size) ? fail(win_error(errno)) : 0;
    } else if (key == SO_BROADCAST && number) {
        return fail(WSAEACCES);
    }
    int rc = key == SO_LINGER ? ::setsockopt(p->fd, SOL_SOCKET, key, &linux_linger, sizeof(linux_linger))
                              : ::setsockopt(p->fd, SOL_SOCKET, key, &number, sizeof(number));
    return rc ? fail(win_error(errno)) : 0;
}

int WINAPI ra2_getsockopt(SOCKET id, int level, int name, char *value, int *len)
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    auto *p = n.require(id);
    if (!p)
        return SOCKET_ERROR;
    if (p->ipx.enabled && (level == WS_NSPROTO_IPX || (level == WS_SOL_SOCKET && name == WS_SO_BROADCAST))) {
        if (!value || !len || *len < int(sizeof(int))) return fail(WSAEFAULT);
        if (level == WS_NSPROTO_IPX && name == WS_IPX_ADDRESS) {
            if (*len < int(sizeof(IPX_ADDRESS_DATA))) return fail(WSAEFAULT);
            IPX_ADDRESS_DATA card{};
            std::memcpy(&card.adapternum, value, sizeof(card.adapternum));
            if (card.adapternum != 0) return fail(WSAEINVAL);
            auto here = ra2::ipx::address(n.ipx.local, 0);
            std::memcpy(card.netnum, here.net, sizeof(here.net));
            std::memcpy(card.nodenum, here.node, sizeof(here.node));
            card.status = TRUE;
            card.maxpkt = ra2::ipx::max_data;
            std::memcpy(value, &card, sizeof(card));
            *len = sizeof(card);
            return 0;
        }
        int number;
        if (level == WS_SOL_SOCKET) number = p->ipx.can_broadcast;
        else if (name == WS_IPX_MAX_ADAPTER_NUM) number = 1;
        else if (name == WS_IPX_MAXSIZE) number = ra2::ipx::max_data;
        else if (name == WS_IPX_PTYPE) number = p->ipx.type;
        else if (name == WS_IPX_FILTERPTYPE) number = p->ipx.filter;
        else return fail(WSAENOPROTOOPT);
        std::memcpy(value, &number, sizeof(number));
        *len = sizeof(number);
        return 0;
    }
    int key = option(name);
    if (level != WS_SOL_SOCKET || key < 0)
        return fail(WSAENOPROTOOPT);
    if (!value || !len || *len < int(sizeof(int)))
        return fail(WSAEFAULT);
    if (key == SO_LINGER) {
        linger var{};
        socklen_t size = sizeof(var);
        if (::getsockopt(p->fd, SOL_SOCKET, key, &var, &size))
            return fail(win_error(errno));
        LINGER win{static_cast<USHORT>(var.l_onoff), static_cast<USHORT>(var.l_linger)};
        std::memcpy(value, &win, sizeof(win));
        *len = sizeof(win);
    } else {
        int number;
        socklen_t size = sizeof(number);
        if (::getsockopt(p->fd, SOL_SOCKET, key, &number, &size))
            return fail(win_error(errno));
        if (key == SO_ERROR)
            number = win_error(number);
        std::memcpy(value, &number, sizeof(number));
        *len = sizeof(number);
    }
    return 0;
}

ULONG WINAPI ra2_htonl(ULONG v) { return htonl(v); }
ULONG WINAPI ra2_ntohl(ULONG v) { return ntohl(v); }
USHORT WINAPI ra2_htons(USHORT v) { return htons(v); }
USHORT WINAPI ra2_ntohs(USHORT v) { return ntohs(v); }

char *WINAPI ra2_inet_ntoa(IN_ADDR ip)
{
    thread_local char text[INET_ADDRSTRLEN];
    return inet_ntop(AF_INET, &ip.WS_s_addr, text, sizeof(text)) ? text : nullptr;
}

HOSTENT *WINAPI ra2_gethostbyname(const char *name)
{
    auto &n = net();
    std::lock_guard guard(n.lock);
    if (!n.users || !name) {
        fail(n.users ? WSAEFAULT : WSANOTINITIALISED);
        return nullptr;
    }
    // Never use DNS. Only the local hostname and loopback aliases are
    // meaningful for the local UDP transport.
    char hostname[256]{};
    bool local = !gethostname(hostname, sizeof(hostname)) && !strcasecmp(name, hostname);
    if (!local && strcasecmp(name, "localhost") && std::strcmp(name, "127.0.0.1")) {
        fail(WSAHOST_NOT_FOUND);
        return nullptr;
    }
    thread_local char host[256];
    thread_local ULONG address;
    thread_local char *aliases[1];
    thread_local char *addresses[2];
    thread_local HOSTENT entry;
    std::memmove(host, name, std::strlen(name) + 1);
    address = htonl(INADDR_LOOPBACK);
    addresses[0] = reinterpret_cast<char *>(&address);
    entry = {host, aliases, WS_AF_INET, 4, addresses};
    return &entry;
}
} // extern "C"
