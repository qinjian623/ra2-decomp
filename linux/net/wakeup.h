// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cerrno>
#include <cstdint>
#include <fcntl.h>
#include <unistd.h>
#ifndef __APPLE__
#include <sys/eventfd.h>
#endif

namespace ra2::net {
#ifdef __APPLE__
inline bool configure(int fd)
{
    return fcntl(fd, F_SETFD, FD_CLOEXEC) == 0 && fcntl(fd, F_SETFL, O_NONBLOCK) == 0;
}
#endif

// A full non-blocking pipe already contains a wakeup. Notifications are
// coalesced under the same lock that protects the set of pending operations.
class Wakeup {
    int input = -1, output = -1;
public:
    Wakeup() = default;
    Wakeup(const Wakeup &) = delete;
    Wakeup &operator=(const Wakeup &) = delete;
    ~Wakeup() { reset(); }

    int descriptor() const { return input; }
    void reset()
    {
        if (output >= 0 && output != input) close(output);
        if (input >= 0) close(input);
        input = output = -1;
    }

    bool create()
    {
#ifdef __APPLE__
        int fds[2];
        if (pipe(fds) < 0) return false;
        input = fds[0];
        output = fds[1];
        if (!configure(input) || !configure(output)) {
            int error = errno;
            reset();
            errno = error;
            return false;
        }
#else
        input = output = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
#endif
        return input >= 0;
    }

    void signal() const
    {
        if (output < 0) return;
        std::uint64_t one = 1;
        while (::write(output, &one, sizeof(one)) < 0 && errno == EINTR) {}
    }

    void drain() const
    {
#ifdef __APPLE__
        char buffer[512];
        for (;;) {
            auto count = ::read(input, buffer, sizeof(buffer));
            if (!count || (count < 0 && errno != EINTR)) break;
        }
#else
        std::uint64_t count;
        while (::read(input, &count, sizeof(count)) < 0 && errno == EINTR) {}
#endif
    }
};
} // namespace ra2::net
