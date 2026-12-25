// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "wakeup.h"
#include <arpa/inet.h>
#include <sys/socket.h>

namespace ra2::net {
inline int datagram()
{
#ifdef __APPLE__
    int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
    if (fd >= 0 && !configure(fd)) {
        int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
#else
    return ::socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
#endif
}

// Both WinSock and IPX must reject a short buffer even when the received
// prefix looks like a valid packet. BSD reports truncation as an output flag.
inline int receive(int fd, char *data, int size, bool peek, sockaddr_in &from)
{
#ifdef __APPLE__
    iovec buffer{data, static_cast<size_t>(size)};
    msghdr message{};
    message.msg_name = &from;
    message.msg_namelen = sizeof(from);
    message.msg_iov = &buffer;
    message.msg_iovlen = 1;
    int count = ::recvmsg(fd, &message, peek ? MSG_PEEK : 0);
    return count >= 0 && (message.msg_flags & MSG_TRUNC) ? size + 1 : count;
#else
    socklen_t length = sizeof(from);
    return ::recvfrom(fd, data, size, MSG_TRUNC | (peek ? MSG_PEEK : 0),
                      reinterpret_cast<sockaddr *>(&from), &length);
#endif
}
} // namespace ra2::net
