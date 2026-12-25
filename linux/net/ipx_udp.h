// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "datagram.h"
#include <arpa/inet.h>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdlib>
#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <wsipx.h>
#include <wsnwlink.h>
#include "ipx_addresses.h"

// The game uses the WinSock IPX datagram API for its LAN mode. Keep the
// original 30-byte IPX header inside UDP. The payload belongs to the engine.
namespace ra2::ipx {
constexpr int max_data = 640;
constexpr unsigned max_nodes = 8;
constexpr unsigned char network[4] = {0, 0, 0, 1};
constexpr unsigned char broadcast[6] = {255, 255, 255, 255, 255, 255};

struct Address {
    unsigned char net[4], node[6];
    in_port_t port;
};
struct Header {
    uint16_t checksum, length;
    unsigned char hops, type;
    Address target, source;
};
static_assert(sizeof(Header) == 30 && sizeof(SOCKADDR_IPX) == sizeof(Address) + 2);

inline Address address(in_addr_t ip, in_port_t port)
{
    Address result{{}, {0x02, 0x52}, port};
    std::memcpy(result.net, network, sizeof(network));
    std::memcpy(result.node + 2, &ip, 4);
    return result;
}

inline void save_address(SOCKADDR *out, int *length, const Address &address)
{
    SOCKADDR_IPX result{};
    result.sa_family = WS_AF_IPX;
    std::memcpy(result.sa_netnum, address.net, 4);
    std::memcpy(result.sa_nodenum, address.node, 6);
    result.sa_socket = address.port;
    std::memcpy(out, &result, sizeof(result));
    *length = sizeof(result);
}

inline int error(int code)
{
    errno = code;
    return -1;
}

#ifdef __APPLE__
// Darwin only assigns 127.0.0.1 to lo0. Give each virtual loopback node
// a different rotation of the nonzero UDP ports. Preserve the original
// IPX node and socket numbers on the wire. LAN addresses are unchanged.
inline in_port_t loop_port(in_addr_t ip, in_port_t port, bool reverse = false)
{
    if (!port) return 0;
    const unsigned delta = ((ntohl(ip) - INADDR_LOOPBACK) * 4093ULL) % 65535;
    return htons(1 + (ntohs(port) - 1 + (reverse ? 65535 - delta : delta)) % 65535);
}

inline void translate(sockaddr_in &addr)
{
    if (ntohl(addr.sin_addr.s_addr) >> 24 == 127) {
        addr.sin_port = loop_port(addr.sin_addr.s_addr, addr.sin_port);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    }
}
#endif

#ifdef RA2_TEST_IPX_ROUTE
extern int test_route(unsigned ip);
#endif

// One kernel-held lease per virtual card, released even on abnormal exit.
// Linux uses an abstract Unix socket. On Darwin reserve a loopback port.
struct Network {
    in_addr_t local = 0;
    std::array<in_addr_t, max_nodes - 1> peers{};
    unsigned count = 0;
    int lease = -1;

    ~Network() { reset(); }

    void reset()
    {
        if (lease >= 0) close(lease);
        lease = -1;
        local = 0;
        count = 0;
    }

    bool peer(in_addr_t ip) const
    {
        for (unsigned i = 0; i < count; ++i)
            if (peers[i] == ip) return true;
        return false;
    }

    static bool allowed(in_addr_t ip)
    {
        unsigned value = ntohl(ip);
        if (!(value & 255) || (value & 255) == 255) return false;
        return (value >> 24) == 127 || (value >> 24) == 10 ||
               (value >> 20) == 0xac1 || (value >> 16) == 0xc0a8;
    }

    AddressIssue configure(const char *bind_ip, const char *list)
    {
        in_addr_t ip;
        if (!bind_ip || inet_pton(AF_INET, bind_ip, &ip) != 1 || !allowed(ip))
            return AddressIssue::local;
        if (!list || !*list) return AddressIssue::peers;
        for (;;) {
            const char *comma = std::strchr(list, ',');
            const size_t size = comma ? size_t(comma - list) : std::strlen(list);
            if (count == peers.size()) return AddressIssue::limit;
            if (!size || size >= INET_ADDRSTRLEN) return AddressIssue::peers;
            char text[INET_ADDRSTRLEN]{};
            std::memcpy(text, list, size);
            in_addr_t next;
            if (inet_pton(AF_INET, text, &next) != 1 || !allowed(next)) return AddressIssue::peers;
            if (next == ip || peer(next)) return AddressIssue::duplicate;
            if (((ntohl(ip) >> 24) == 127) != ((ntohl(next) >> 24) == 127)) return AddressIssue::mixed;
            peers[count++] = next;
            if (!comma) break;
            list = comma + 1;
        }
        local = ip;
        return AddressIssue::none;
    }

    int start()
    {
        if (local) return 0;
        count = 0; // A previous attempt may have rejected a partial peer list.
        const char *ip = std::getenv("RA2_IPX_LOCAL");
        const char *list = std::getenv("RA2_IPX_PEERS");
        if ((ip && *ip) || (list && *list))
            return configure(ip, list) == AddressIssue::none ? 0 : error(EINVAL);

        constexpr unsigned base = 0x7f524100; // 127.82.65.1 through 127.82.65.8
#ifdef __APPLE__
        lease = ra2::net::datagram();
        if (lease < 0) return -1;
        sockaddr_in name{};
        name.sin_family = AF_INET;
        name.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#else
        lease = ::socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
        if (lease < 0) return -1;
        sockaddr_un name{};
        name.sun_family = AF_UNIX;
        constexpr char prefix[] = "\0ra2-ipx-";
        std::memcpy(name.sun_path, prefix, sizeof(prefix) - 1);
#endif
        for (unsigned i = 1; i <= max_nodes; ++i) {
#ifdef __APPLE__
            name.sin_port = htons(41912 + i);
            if (::bind(lease, reinterpret_cast<sockaddr *>(&name), sizeof(name)) == 0) {
#else
            name.sun_path[sizeof(prefix) - 1] = char('0' + i);
            if (::bind(lease, reinterpret_cast<sockaddr *>(&name),
                       offsetof(sockaddr_un, sun_path) + sizeof(prefix)) == 0) {
#endif
                local = htonl(base + i);
                for (unsigned j = 1; j <= max_nodes; ++j)
                    if (i != j) peers[count++] = htonl(base + j);
                return 0;
            }
            if (errno != EADDRINUSE) break;
        }
        int saved = errno;
        reset();
        return error(saved);
    }
};

struct Socket {
    bool enabled = false, can_broadcast = false;
    int type = 0, filter = -1;
    Address source{};

    int bind(int fd, const Network &net, const SOCKADDR_IPX &requested)
    {
        Address here = address(net.local, requested.sa_socket);
        constexpr unsigned char zero[6]{};
        if ((std::memcmp(requested.sa_netnum, zero, 4) && std::memcmp(requested.sa_netnum, here.net, 4)) ||
            (std::memcmp(requested.sa_nodenum, zero, 6) && std::memcmp(requested.sa_nodenum, here.node, 6)))
            return error(EADDRNOTAVAIL);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = net.local;
        addr.sin_port = here.port;
#ifdef __APPLE__
        translate(addr);
#endif
        if (::bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) != 0) return -1;
        socklen_t size = sizeof(addr);
        if (::getsockname(fd, reinterpret_cast<sockaddr *>(&addr), &size)) return -1;
        here.port = addr.sin_port;
#ifdef __APPLE__
        if (ntohl(net.local) >> 24 == 127)
            here.port = loop_port(net.local, here.port, true);
#endif
        source = here;
        return 0;
    }

    int send(int fd, const Network &net, const char *data, int len, const SOCKADDR_IPX &to) const
    {
        if (len > max_data) return error(EMSGSIZE);
        if (!to.sa_socket) return error(EINVAL);
        const bool all = !std::memcmp(to.sa_nodenum, broadcast, 6);
        if (all && !can_broadcast) return error(EACCES);
        in_addr_t ip;
        std::memcpy(&ip, to.sa_nodenum + 2, sizeof(ip));
        Address target = address(ip, to.sa_socket);
        if (all) {
            std::memcpy(target.node, broadcast, 6);
        } else if (std::memcmp(to.sa_nodenum, target.node, 6) || (ip != net.local && !net.peer(ip))) {
            return error(EHOSTUNREACH);
        }
        constexpr unsigned char zero[4]{};
        if (std::memcmp(to.sa_netnum, zero, 4) && std::memcmp(to.sa_netnum, network, 4) &&
            !(all && !std::memcmp(to.sa_netnum, broadcast, 4)))
            return error(ENETUNREACH);

        Header header{0xffff, htons(sizeof(Header) + len), 0, static_cast<unsigned char>(type), target, source};
        char packet[sizeof(Header) + max_data];
        std::memcpy(packet, &header, sizeof(header));
        if (len) std::memcpy(packet + sizeof(header), data, len);
        // Broadcast only to the configured peers. Never enable IP broadcast.
        sockaddr_in dst{};
        dst.sin_family = AF_INET;
        // One unreachable route must not block announcements to other
        // peers. If no datagram was accepted, preserve the first error.
        bool sent = false;
        int first_error = 0;
        for (unsigned i = 0; i < (all ? net.count : 1); ++i) {
            dst.sin_addr.s_addr = all ? net.peers[i] : ip;
            dst.sin_port = target.port;
#ifdef RA2_TEST_IPX_ROUTE
            if (int err = test_route(ntohl(dst.sin_addr.s_addr))) {
                if (!first_error) first_error = err;
                continue;
            }
#endif
#ifdef __APPLE__
            translate(dst);
#endif
            if (::sendto(fd, packet, sizeof(header) + len, MSG_NOSIGNAL,
                         reinterpret_cast<sockaddr *>(&dst), sizeof(dst)) >= 0)
                sent = true;
            else if (!first_error)
                first_error = errno;
        }
        return sent ? len : error(first_error ? first_error : EHOSTUNREACH);
    }

    int receive(int fd, const Network &net, char *data, int len, bool peek, SOCKADDR *from, int *size) const
    {
        // A type-filtered datagram must leave the queue even on MSG_PEEK.
        // Limit work under the shared socket lock before rearming FD_READ.
        for (int attempt = 0; attempt < 16; ++attempt) {
            char packet[sizeof(Header) + max_data];
            sockaddr_in src{};
            int bytes = ra2::net::receive(fd, packet, sizeof(packet), peek, src);
            if (bytes < 0) return -1;
            Header header{};
            if (bytes >= int(sizeof(Header))) std::memcpy(&header, packet, sizeof(header));
#ifdef __APPLE__
            if (ntohl(net.local) >> 24 == 127) {
                in_addr_t node;
                std::memcpy(&node, header.source.node + 2, sizeof(node));
                // Verify the physical sender against the claimed virtual IP
                // and port before applying the ordinary IPX peer checks.
                if (src.sin_addr.s_addr == htonl(INADDR_LOOPBACK) &&
                    src.sin_port == loop_port(node, header.source.port)) {
                    src.sin_addr.s_addr = node;
                    src.sin_port = header.source.port;
                } else {
                    src.sin_addr.s_addr = 0;
                }
            }
#endif
            Address sender = address(src.sin_addr.s_addr, src.sin_port);
            if (bytes >= int(sizeof(Header)) && bytes <= int(sizeof(packet)) &&
                (src.sin_addr.s_addr == net.local || net.peer(src.sin_addr.s_addr)) &&
                ntohs(header.length) == bytes && header.checksum == 0xffff &&
                (filter < 0 || header.type == filter) &&
                !std::memcmp(&header.source, &sender, sizeof(sender)) &&
                !std::memcmp(header.target.net, network, 4) && header.target.port == source.port &&
                (!std::memcmp(header.target.node, source.node, 6) || !std::memcmp(header.target.node, broadcast, 6))) {
                int payload = bytes - sizeof(header);
                if (len && payload) std::memcpy(data, packet + sizeof(header), payload > len ? len : payload);
                if (from) save_address(from, size, sender);
                return payload;
            }
            if (peek && ::recv(fd, packet, sizeof(packet), 0) < 0) return -1;
        }
        return error(EAGAIN);
    }
};
} // namespace ra2::ipx
