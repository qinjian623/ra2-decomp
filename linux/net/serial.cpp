// SPDX-License-Identifier: GPL-3.0-or-later
#include "handles.h"

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdlib>
#include <fcntl.h>
#ifndef __APPLE__
#include <linux/serial.h>
#endif
#include <mutex>
#include <poll.h>
#include <string_view>
#include "wakeup.h"
#include <sys/file.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <vector>
#include "serial.h"

namespace {
using Clock = std::chrono::steady_clock;
using Millis = std::chrono::milliseconds;
using ra2::platform::lookup;

BOOL fail(DWORD error)
{
    SetLastError(error);
    return FALSE;
}

DWORD io_error()
{
    switch (errno) {
    case EACCES: case EPERM: case ELOOP: return ERROR_ACCESS_DENIED;
    case EBUSY: case EAGAIN: return ERROR_SHARING_VIOLATION;
    case ENOENT: return ERROR_FILE_NOT_FOUND;
    case ENODEV: case ENXIO: case EIO: return ERROR_DEVICE_NOT_CONNECTED;
    case ENOTTY: case EOPNOTSUPP: return ERROR_NOT_SUPPORTED;
    case EINVAL: return ERROR_INVALID_PARAMETER;
    default: return ERROR_IO_DEVICE;
    }
}

char port_number(const char *name)
{
    std::string_view port(name ? name : "");
    if (port.substr(0, 4) == "\\\\.\\")
        port.remove_prefix(4);
    if (port.size() != 4 || (port[0] != 'C' && port[0] != 'c') ||
        (port[1] != 'O' && port[1] != 'o') || (port[2] != 'M' && port[2] != 'm') ||
        port[3] < '1' || port[3] > '9')
        return 0;
    return port[3];
}

bool device_path(std::string_view path)
{
    // A game option can only select a COM number, never an arbitrary system file.
#ifdef __APPLE__
    for (std::string_view prefix : {"/dev/tty.", "/dev/cu."}) {
        if (path.size() > prefix.size() && path.substr(0, prefix.size()) == prefix &&
            path.find('/', prefix.size()) == std::string_view::npos)
            return true;
    }
    for (std::string_view prefix : {"/dev/ttys"}) {
#else
    for (std::string_view prefix : {"/dev/ttyS", "/dev/ttyUSB", "/dev/ttyACM",
                                    "/dev/ttyAMA", "/dev/rfcomm", "/dev/pts/"}) {
#endif
        if (path.size() > prefix.size() && path.substr(0, prefix.size()) == prefix &&
            path.find_first_not_of("0123456789", prefix.size()) == std::string_view::npos)
            return true;
    }
    return false;
}

constexpr struct { DWORD baud; speed_t speed; } speeds[] = {
    {110, B110}, {300, B300}, {600, B600}, {1200, B1200}, {2400, B2400},
    {4800, B4800}, {9600, B9600}, {19200, B19200}, {38400, B38400},
    {57600, B57600}, {115200, B115200}, {230400, B230400},
};

struct Transfer {
    OVERLAPPED *overlap = nullptr;
    unsigned char *data = nullptr;
    DWORD size = 0;
    DWORD done = 0;
    DWORD status = ERROR_SUCCESS;
    Clock::time_point deadline = Clock::time_point::max();
    Clock::time_point total = Clock::time_point::max();
    DWORD interval = 0;

    bool pending() const { return status == ERROR_IO_PENDING; }

    void finish(DWORD result)
    {
        if (!pending())
            return;
        status = result;
        overlap->InternalHigh = done;
        overlap->Internal = result;
        SetEvent(overlap->hEvent);
    }

    void advance(int fd, bool writing)
    {
        if (!pending())
            return;
        if (Clock::now() >= deadline) {
            finish(writing ? ERROR_TIMEOUT : ERROR_SUCCESS);
            return;
        }
        if (done != size) {
            auto n = writing ? ::write(fd, data + done, size - done)
                             : ::read(fd, data + done, size - done);
            if (n > 0) {
                done += n;
                if (interval && interval != MAXDWORD)
                    deadline = std::min(total, Clock::now() + Millis(interval));
            } else if (n == 0) {
                finish(ERROR_DEVICE_NOT_CONNECTED);
                return;
            } else if (errno != EAGAIN && errno != EINTR) {
                finish(io_error());
                return;
            }
        }
        if (done == size || (interval == MAXDWORD && (done || total == Clock::time_point::max())))
            finish(ERROR_SUCCESS);
    }
};

// WinModemClass keeps one outstanding read and one outstanding write per port.
// An idle port sleeps on the wake descriptor, including after a peer disconnects.
struct Port final : ra2::platform::Handle {
    int fd = -1;
    ra2::net::Wakeup wake;
    termios saved{};
    bool configured = false;
#ifndef __APPLE__
    serial_icounter_struct counters{};
    bool has_counters = false;
#endif
    DCB state{};
    COMMTIMEOUTS timeouts{};
    Transfer rx, tx;
    std::vector<unsigned char> output;
    std::mutex mutex;
    std::thread worker;
    bool stopping = false;

    void notify()
    {
        wake.signal();
    }

    void run()
    {
        std::unique_lock<std::mutex> lock(mutex);
        while (!stopping) {
            short events = 0;
            auto end = Clock::time_point::max();
            if (rx.pending()) {
                events |= POLLIN;
                end = rx.deadline;
            }
            if (tx.pending()) {
                events |= POLLOUT;
                end = std::min(end, tx.deadline);
            }
            pollfd fds[] = {{wake.descriptor(), POLLIN, 0}, {events ? fd : -1, events, 0}};
            int wait = -1;
            if (end != Clock::time_point::max())
                wait = std::clamp<long long>(std::chrono::ceil<Millis>(end - Clock::now()).count(),
                                             0, INT_MAX);
            lock.unlock();
            int ready = poll(fds, 2, wait);
            if (ready > 0 && fds[0].revents) {
                wake.drain();
            }
            lock.lock();
            if (stopping)
                break;
            if (ready < 0 && errno == EINTR)
                continue;
            if (ready < 0 || (fds[1].revents & POLLNVAL)) {
                rx.finish(ERROR_IO_DEVICE);
                tx.finish(ERROR_IO_DEVICE);
                continue;
            }
            rx.advance(fd, false);
            tx.advance(fd, true);
            if (fds[1].revents & (POLLHUP | POLLERR)) {
                rx.finish(ERROR_DEVICE_NOT_CONNECTED);
                tx.finish(ERROR_DEVICE_NOT_CONNECTED);
            }
        }
        rx.finish(ERROR_OPERATION_ABORTED);
        tx.finish(ERROR_OPERATION_ABORTED);
    }

    ~Port() override
    {
        if (worker.joinable()) {
            {
                std::lock_guard<std::mutex> lock(mutex);
                stopping = true;
                notify();
            }
            worker.join();
        }
        if (configured)
            tcsetattr(fd, TCSANOW, &saved);
        if (fd >= 0)
            close(fd);
    }

    BOOL start(bool writing, void *buffer, DWORD size, DWORD *count, OVERLAPPED *ov)
    {
        std::lock_guard<std::mutex> lock(mutex);
        Transfer &op = writing ? tx : rx;
        Transfer &other = writing ? rx : tx;
        if (op.pending() || (other.pending() && other.overlap == ov) ||
            (!buffer && size) || size > INT_MAX || !ov || !ov->hEvent)
            return fail(ERROR_INVALID_PARAMETER);
        if (other.overlap == ov)
            other.overlap = nullptr;
        auto *bytes = static_cast<unsigned char *>(buffer);
        if (writing && size) {
            // The game reuses its packet buffer as soon as WriteFile returns.
            try {
                output.assign(bytes, bytes + size);
            } catch (const std::bad_alloc &) {
                return fail(ERROR_NOT_ENOUGH_MEMORY);
            }
            bytes = output.data();
        }
        if (!ResetEvent(ov->hEvent))
            return FALSE;
        ov->InternalHigh = 0;
        ov->Internal = ERROR_IO_PENDING;
        op = {ov, bytes, size, 0, ERROR_IO_PENDING};
        DWORD constant = writing ? timeouts.WriteTotalTimeoutConstant : timeouts.ReadTotalTimeoutConstant;
        DWORD multiplier = writing ? timeouts.WriteTotalTimeoutMultiplier : timeouts.ReadTotalTimeoutMultiplier;
        auto ms = constant + static_cast<std::uint64_t>(size) * multiplier;
        if (ms)
            op.total = op.deadline = Clock::now() + Millis(std::min<std::uint64_t>(ms, MAXDWORD));
        op.interval = writing ? 0 : timeouts.ReadIntervalTimeout;
        op.advance(fd, writing);
        if (op.pending())
            notify();
        if (op.status != ERROR_SUCCESS)
            return fail(op.status);
        if (count)
            *count = op.done;
        return TRUE;
    }
};
std::shared_ptr<Port> overlapped_port(HANDLE key)
{
    auto value = ra2::platform::find_handle(key);
    auto port = std::dynamic_pointer_cast<Port>(value);
    if (!port)
        SetLastError(value ? ERROR_NOT_SUPPORTED : ERROR_INVALID_HANDLE);
    return port;
}
} // namespace

namespace ra2::serial
{
bool is_port(const char *name) { return port_number(name) != 0; }

HANDLE open(const char *name)
{
    auto failure = [](DWORD error) {
        SetLastError(error);
        return INVALID_HANDLE_VALUE;
    };
    char variable[] = "RA2_COM1";
    variable[7] = port_number(name);
    if (!variable[7])
        return failure(ERROR_INVALID_NAME);
    auto path = std::getenv(variable);
    if (!path || !*path)
        return failure(ERROR_FILE_NOT_FOUND);
    if (!device_path(path))
        return failure(ERROR_ACCESS_DENIED);

    try {
        auto port = std::make_shared<Port>();
        port->fd = ::open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC | O_NOCTTY | O_NOFOLLOW);
        if (port->fd < 0 || flock(port->fd, LOCK_EX | LOCK_NB) < 0 ||
            tcgetattr(port->fd, &port->saved) < 0)
            return failure(io_error());
#ifndef __APPLE__
        port->has_counters = ioctl(port->fd, TIOCGICOUNT, &port->counters) == 0;
#endif
        if (!port->wake.create())
            return failure(io_error());
        auto &dcb = port->state;
        dcb.DCBlength = sizeof dcb;
        dcb.fBinary = TRUE;
        switch (port->saved.c_cflag & CSIZE) {
        case CS5: dcb.ByteSize = 5; break;
        case CS6: dcb.ByteSize = 6; break;
        case CS7: dcb.ByteSize = 7; break;
        default: dcb.ByteSize = 8; break;
        }
        if (port->saved.c_cflag & CRTSCTS) {
            dcb.fOutxCtsFlow = TRUE;
            dcb.fRtsControl = RTS_CONTROL_HANDSHAKE;
        }
        dcb.StopBits = port->saved.c_cflag & CSTOPB ? TWOSTOPBITS : ONESTOPBIT;
        if (port->saved.c_cflag & PARENB)
            dcb.Parity = port->saved.c_cflag & PARODD ? ODDPARITY : EVENPARITY;
        dcb.fOutX = (port->saved.c_iflag & IXON) != 0;
        dcb.fInX = (port->saved.c_iflag & IXOFF) != 0;
        dcb.XonChar = port->saved.c_cc[VSTART];
        dcb.XoffChar = port->saved.c_cc[VSTOP];
        for (auto speed : speeds)
            if (speed.speed == cfgetospeed(&port->saved))
                dcb.BaudRate = speed.baud;
        port->worker = std::thread(&Port::run, port.get());
        HANDLE key = ra2::platform::publish(port);
        return key ? key : INVALID_HANDLE_VALUE;
    } catch (const std::bad_alloc &) {
        return failure(ERROR_NOT_ENOUGH_MEMORY);
    } catch (const std::system_error &) {
        return failure(ERROR_NO_SYSTEM_RESOURCES);
    }
}

BOOL read(HANDLE key, void *buffer, DWORD size, DWORD *count, OVERLAPPED *ov)
{
    auto port = overlapped_port(key);
    return port && port->start(false, buffer, size, count, ov);
}

BOOL write(HANDLE key, const void *buffer, DWORD size, DWORD *count, OVERLAPPED *ov)
{
    auto port = overlapped_port(key);
    return port && port->start(true, const_cast<void *>(buffer), size, count, ov);
}
} // namespace ra2::serial

extern "C" {
BOOL WINAPI GetOverlappedResult(HANDLE key, OVERLAPPED *ov, DWORD *count, BOOL wait)
{
    auto port = lookup<Port>(key);
    if (!port)
        return FALSE;
    if (!ov || !count)
        return fail(ERROR_INVALID_PARAMETER);
    std::unique_lock<std::mutex> lock(port->mutex);
    auto &op = port->rx.overlap == ov ? port->rx : port->tx;
    if (op.overlap != ov)
        return fail(ERROR_INVALID_PARAMETER);
    if (op.pending()) {
        if (!wait)
            return fail(ERROR_IO_INCOMPLETE);
        auto event = ov->hEvent;
        lock.unlock();
        // CloseHandle must be able to cancel I/O while this call waits.
        port.reset();
        if (WaitForSingleObject(event, INFINITE) != WAIT_OBJECT_0)
            return FALSE;
        if (!ra2::platform::find_handle(key))
            return fail(ERROR_OPERATION_ABORTED);
        return GetOverlappedResult(key, ov, count, FALSE);
    }
    *count = op.done;
    return op.status == ERROR_SUCCESS || fail(op.status);
}

BOOL WINAPI SetupComm(HANDLE key, DWORD, DWORD)
{
    // The queue capacities are hints. The kernel manages tty queue sizes.
    return lookup<Port>(key) != nullptr;
}

BOOL WINAPI SetCommTimeouts(HANDLE key, COMMTIMEOUTS *timeouts)
{
    auto port = lookup<Port>(key);
    if (!port)
        return FALSE;
    if (!timeouts)
        return fail(ERROR_INVALID_PARAMETER);
    std::lock_guard<std::mutex> lock(port->mutex);
    port->timeouts = *timeouts;
    return TRUE;
}

BOOL WINAPI GetCommState(HANDLE key, DCB *dcb)
{
    auto port = lookup<Port>(key);
    if (!port)
        return FALSE;
    if (!dcb)
        return fail(ERROR_INVALID_PARAMETER);
    std::lock_guard<std::mutex> lock(port->mutex);
    *dcb = port->state;
    return TRUE;
}

BOOL WINAPI SetCommState(HANDLE key, DCB *dcb)
{
    auto port = lookup<Port>(key);
    if (!port)
        return FALSE;
    if (!dcb || !dcb->fBinary || dcb->ByteSize < 5 || dcb->ByteSize > 8 ||
        (dcb->StopBits != ONESTOPBIT && dcb->StopBits != TWOSTOPBITS) ||
        dcb->Parity > EVENPARITY)
        return fail(ERROR_INVALID_PARAMETER);
    speed_t baud = 0;
    for (auto speed : speeds)
        if (dcb->BaudRate == speed.baud)
            baud = speed.speed;
    if (!baud)
        return fail(ERROR_INVALID_PARAMETER);
    std::lock_guard<std::mutex> lock(port->mutex);
    auto tty = port->saved;
    cfmakeraw(&tty);
    tty.c_cflag &= ~(CSIZE | PARENB | PARODD | CSTOPB | CRTSCTS);
#ifdef CMSPAR
    tty.c_cflag &= ~CMSPAR;
#endif
    constexpr tcflag_t bits[] = {CS5, CS6, CS7, CS8};
    tty.c_cflag |= CLOCAL | CREAD | bits[dcb->ByteSize - 5];
    if (dcb->StopBits == TWOSTOPBITS)
        tty.c_cflag |= CSTOPB;
    if (dcb->Parity != NOPARITY)
        tty.c_cflag |= PARENB | (dcb->Parity == ODDPARITY ? PARODD : 0);
    if (dcb->fOutxCtsFlow || dcb->fRtsControl == RTS_CONTROL_HANDSHAKE)
        tty.c_cflag |= CRTSCTS;
    tty.c_iflag &= ~(IXON | IXOFF | IXANY | INPCK);
    if (dcb->fParity)
        tty.c_iflag |= INPCK;
    if (dcb->fOutX)
        tty.c_iflag |= IXON;
    if (dcb->fInX)
        tty.c_iflag |= IXOFF;
    tty.c_cc[VSTART] = dcb->XonChar;
    tty.c_cc[VSTOP] = dcb->XoffChar;
    if (cfsetspeed(&tty, baud) || tcsetattr(port->fd, TCSANOW, &tty))
        return fail(io_error());
    port->configured = true;
    port->state = *dcb;
    return TRUE;
}

BOOL WINAPI PurgeComm(HANDLE key, DWORD flags)
{
    auto port = lookup<Port>(key);
    if (!port)
        return FALSE;
    if (!flags || (flags & ~(PURGE_TXABORT | PURGE_RXABORT | PURGE_TXCLEAR | PURGE_RXCLEAR)))
        return fail(ERROR_INVALID_PARAMETER);
    std::lock_guard<std::mutex> lock(port->mutex);
    if (flags & PURGE_TXABORT)
        port->tx.finish(ERROR_OPERATION_ABORTED);
    if (flags & PURGE_RXABORT)
        port->rx.finish(ERROR_OPERATION_ABORTED);
    port->notify();
    if (flags & (PURGE_TXCLEAR | PURGE_RXCLEAR)) {
        int action = !(flags & PURGE_TXCLEAR) ? TCIFLUSH :
                     !(flags & PURGE_RXCLEAR) ? TCOFLUSH : TCIOFLUSH;
        if (tcflush(port->fd, action))
            return fail(io_error());
    }
    return TRUE;
}

BOOL WINAPI ClearCommError(HANDLE key, DWORD *errors, COMSTAT *status)
{
    auto port = lookup<Port>(key);
    if (!port)
        return FALSE;
    std::lock_guard<std::mutex> lock(port->mutex);
    DWORD flags = 0;
#ifndef __APPLE__
    if (port->has_counters) {
        serial_icounter_struct now{};
        if (ioctl(port->fd, TIOCGICOUNT, &now))
            return fail(io_error());
        const auto &prev = port->counters;
        if (now.frame != prev.frame) flags |= CE_FRAME;
        if (now.brk != prev.brk) flags |= CE_BREAK;
        if (now.overrun != prev.overrun) flags |= CE_OVERRUN;
        if (now.buf_overrun != prev.buf_overrun) flags |= CE_RXOVER;
        if (now.parity != prev.parity) flags |= CE_RXPARITY;
        port->counters = now;
    }
#endif
    if (errors)
        *errors = flags;
    if (status) {
        int incoming, outgoing;
        if (ioctl(port->fd, FIONREAD, &incoming) || ioctl(port->fd, TIOCOUTQ, &outgoing))
            return fail(io_error());
        *status = {};
        status->cbInQue = incoming;
        status->cbOutQue = outgoing;
    }
    return TRUE;
}

BOOL WINAPI GetCommMask(HANDLE key, DWORD *mask)
{
    if (!lookup<Port>(key))
        return FALSE;
    if (!mask)
        return fail(ERROR_INVALID_PARAMETER);
    *mask = 0; // No SetCommMask / WaitCommEvent calls in the game.
    return TRUE;
}

BOOL WINAPI GetCommModemStatus(HANDLE key, DWORD *status)
{
    auto port = lookup<Port>(key);
    if (!port)
        return FALSE;
    if (!status)
        return fail(ERROR_INVALID_PARAMETER);
    int lines;
    if (ioctl(port->fd, TIOCMGET, &lines))
        return fail(io_error());
    *status = (lines & TIOCM_CTS ? MS_CTS_ON : 0) | (lines & TIOCM_DSR ? MS_DSR_ON : 0) |
              (lines & TIOCM_RI ? MS_RING_ON : 0) | (lines & TIOCM_CD ? MS_RLSD_ON : 0);
    return TRUE;
}

BOOL WINAPI EscapeCommFunction(HANDLE key, DWORD action)
{
    auto port = lookup<Port>(key);
    if (!port)
        return FALSE;
    int line;
    switch (action) {
    case SETDTR: case CLRDTR: line = TIOCM_DTR; break;
    case SETRTS: case CLRRTS: line = TIOCM_RTS; break;
    case SETBREAK: return !ioctl(port->fd, TIOCSBRK) || fail(io_error());
    case CLRBREAK: return !ioctl(port->fd, TIOCCBRK) || fail(io_error());
    case SETXON: return !tcflow(port->fd, TCOON) || fail(io_error());
    case SETXOFF: return !tcflow(port->fd, TCOOFF) || fail(io_error());
    default: return fail(ERROR_INVALID_PARAMETER);
    }
    int request = action == SETDTR || action == SETRTS ? TIOCMBIS : TIOCMBIC;
    return !ioctl(port->fd, request, &line) || fail(io_error());
}

BOOL WINAPI SetCommBreak(HANDLE key) { return EscapeCommFunction(key, SETBREAK); }
BOOL WINAPI ClearCommBreak(HANDLE key) { return EscapeCommFunction(key, CLRBREAK); }
} // extern "C"
