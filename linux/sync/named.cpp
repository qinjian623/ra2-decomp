// SPDX-License-Identifier: GPL-3.0-or-later
#include "named.h"
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#ifdef __APPLE__
#include <algorithm>
#include <cstdlib>
#include <thread>
#if __has_include(<os/os_sync_wait_on_address.h>)
#include <os/os_sync_wait_on_address.h>
#define RA2_OS_SYNC
#endif
#else
#include <linux/futex.h>
#include <sys/syscall.h>
#endif
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include <windows.h>

namespace ra2::sync {
namespace {
// The byte ranges are advisory locks only. No bytes are written by fcntl.
// Byte 0 tracks attached processes, then one byte per object and one per TID.
constexpr unsigned capacity = 1024;
constexpr unsigned owner_key = capacity + 1;

bool record(int fd, off_t key, int command, short &type)
{
    struct flock range{};
    range.l_type = type;
    range.l_whence = SEEK_SET;
    range.l_start = key;
    range.l_len = 1;
    while (fcntl(fd, command, &range) < 0) {
        if (errno != EINTR)
            return false;
    }
    type = range.l_type;
    return true;
}

bool exclusive(int fd, int operation)
{
#ifdef __APPLE__
    // Darwin flock and byte-range locks conflict. Keep the registry lock
    // outside the ranges that track process, handle and thread lifetimes.
    short type = operation == LOCK_EX ? F_WRLCK : F_UNLCK;
    return record(fd, off_t{1} << 34, F_OFD_SETLKW, type);
#else
    while (flock(fd, operation) < 0) {
        if (errno != EINTR)
            return false;
    }
    return true;
#endif
}

int open_registry(const char *path, int flags)
{
#ifdef __APPLE__
    // Darwin POSIX shared memory descriptors do not support record locks.
    return ::open(path, flags | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
#else
    return shm_open(path, flags | O_RDWR | O_CLOEXEC, 0600);
#endif
}

bool failure()
{
    switch (errno) {
    case EMFILE:
    case ENFILE: SetLastError(ERROR_TOO_MANY_OPEN_FILES); break;
    case ENOSPC:
    case ENOMEM: SetLastError(ERROR_NOT_ENOUGH_MEMORY); break;
    default: SetLastError(ERROR_ACCESS_DENIED); break;
    }
    return false;
}
} // namespace

struct Registry::Shared {
    std::uint32_t sequence;
    struct Slot {
        char name[MAX_PATH];
        bool mutex;
        Value value;
    } slots[capacity];
};

Lease::~Lease() { reset(); }

void Lease::reset()
{
    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}

Registry::~Registry()
{
    if (fd < 0)
        return;
    if (exclusive(fd, LOCK_EX)) {
        short type = F_UNLCK;
        if (record(fd, 0, F_OFD_SETLK, type) && !live(0)) {
#ifdef __APPLE__
            unlink(path);
#else
            shm_unlink(path);
#endif
        }
    }
    munmap(shared, sizeof(Shared));
    close(fd);
}

bool Registry::lock()
{
    if (shared)
        return exclusive(fd, LOCK_EX) || failure();

#ifdef __APPLE__
    const char *dir = std::getenv("TMPDIR");
    int length = std::snprintf(path, sizeof(path), "%s/ra2-sync-v1-%u",
                               dir && *dir ? dir : "/tmp", geteuid());
    if (length < 0 || static_cast<size_t>(length) >= sizeof(path)) {
        SetLastError(ERROR_INVALID_NAME);
        return false;
    }
#else
    std::snprintf(path, sizeof(path), "/ra2-linux-sync-v1-%u", geteuid());
#endif
    for (;;) {
        int next = open_registry(path, O_CREAT);
        if (next < 0)
            return failure();
        struct stat meta{};
        if (exclusive(next, LOCK_EX) && fstat(next, &meta) == 0) {
            // The last process may have unlinked this instance after open.
            if (!meta.st_nlink) {
                close(next);
                continue;
            }
            if (!S_ISREG(meta.st_mode) || meta.st_uid != geteuid() || (meta.st_mode & 077) ||
                (meta.st_size && meta.st_size != sizeof(Shared))) {
                close(next);
                SetLastError(ERROR_ACCESS_DENIED);
                return false;
            }
#ifdef __APPLE__
            int error = !meta.st_size && ftruncate(next, sizeof(Shared)) < 0 ? errno : 0;
#else
            // Reserve the storage before mapping: touching a sparse page
            // after tmpfs runs out of space would deliver SIGBUS.
            int error = posix_fallocate(next, 0, sizeof(Shared));
#endif
            if (error) {
                close(next);
                errno = error;
                return failure();
            }
            short type = F_RDLCK;
            if (record(next, 0, F_OFD_SETLK, type)) {
                void *view = mmap(nullptr, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED, next, 0);
                if (view != MAP_FAILED) {
                    shared = static_cast<Shared *>(view);
                    fd = next;
                    return true;
                }
            }
        }
        close(next);
        return failure();
    }
}

void Registry::unlock()
{
    exclusive(fd, LOCK_UN);
}

bool Registry::lease(Lease &handle, unsigned key)
{
    handle.fd = open_registry(path, 0);
    short type = F_RDLCK;
    if (handle.fd < 0 || !record(handle.fd, key, F_OFD_SETLK, type)) {
        handle.reset();
        return failure();
    }
    return true;
}

bool Registry::live(unsigned key) const
{
    short type = F_WRLCK;
    // An unexpected query failure must never let us reuse a live object.
    return !record(fd, key, F_OFD_GETLK, type) || type != F_UNLCK;
}

Value *Registry::open(Lease &handle, const char *name, bool mutex, bool create, bool &created)
{
    if (std::strlen(name) >= MAX_PATH) {
        SetLastError(ERROR_INVALID_NAME);
        return nullptr;
    }
    unsigned free = capacity;
    for (unsigned i = 0; i < capacity; ++i) {
        auto &slot = shared->slots[i];
        if (!slot.name[0]) {
            free = i;
            break;
        }
        if (std::strncmp(slot.name, name, MAX_PATH))
            continue;
        if (!live(i + 1)) {
            free = i;
            break;
        }
        if (slot.mutex != mutex) {
            SetLastError(ERROR_INVALID_HANDLE);
            return nullptr;
        }
        created = false;
        return lease(handle, i + 1) ? &slot.value : nullptr;
    }
    if (!create) {
        SetLastError(ERROR_FILE_NOT_FOUND);
        return nullptr;
    }
    if (free == capacity) {
        // Names with no remaining handles are immediately invisible. Reuse
        // their slots even when the last handle vanished in a crashed process.
        for (unsigned i = 0; i < capacity; ++i) {
            if (!live(i + 1)) {
                free = i;
                break;
            }
        }
        if (free == capacity) {
            SetLastError(ERROR_TOO_MANY_OPEN_FILES);
            return nullptr;
        }
    }
    auto &slot = shared->slots[free];
    std::strcpy(slot.name, name);
    slot.mutex = mutex;
    slot.value = {};
    created = true;
    return lease(handle, free + 1) ? &slot.value : nullptr;
}

bool Registry::register_owner(Lease &owner, std::uint32_t tid)
{
    if (owner)
        return true;
    // A previous owner may have died and its Linux TID been reused before
    // another waiter noticed. Retire its claims before publishing this TID.
    for (auto &slot : shared->slots) {
        if (slot.mutex && slot.value.tid == tid) {
            slot.value = {};
            slot.value.abandoned = true;
        }
    }
    return lease(owner, owner_key + tid);
}

bool Registry::owner_alive(std::uint32_t tid) const
{
    return live(owner_key + tid);
}

std::uint32_t Registry::sequence() const
{
    return __atomic_load_n(&shared->sequence, __ATOMIC_ACQUIRE);
}

void Registry::wake()
{
    if (shared) {
        __atomic_fetch_add(&shared->sequence, 1, __ATOMIC_RELEASE);
#ifdef RA2_OS_SYNC
        if (__builtin_available(macOS 14.4, *))
            os_sync_wake_by_address_all(&shared->sequence, sizeof(shared->sequence),
                                        OS_SYNC_WAKE_BY_ADDRESS_SHARED);
#elif !defined(__APPLE__)
        syscall(SYS_futex, &shared->sequence, FUTEX_WAKE, INT_MAX, nullptr, nullptr, 0);
#endif
    }
}

bool Registry::wait(std::uint32_t expected, std::chrono::nanoseconds duration)
{
    using namespace std::chrono;
#ifdef __APPLE__
#ifdef RA2_OS_SYNC
    if (__builtin_available(macOS 14.4, *)) {
        auto status = os_sync_wait_on_address_with_timeout(
            &shared->sequence, expected, sizeof(shared->sequence), OS_SYNC_WAIT_ON_ADDRESS_SHARED,
            OS_CLOCK_MACH_ABSOLUTE_TIME, duration.count());
        return status >= 0 || errno == EAGAIN || errno == EINTR || errno == ETIMEDOUT || failure();
    }
#endif
    // On older macOS only inter-process waits need a bounded recheck.
    if (sequence() == expected)
        std::this_thread::sleep_for(std::min(duration, nanoseconds(milliseconds(2))));
    return true;
#else
    auto sec = duration_cast<seconds>(duration);
    timespec ts{static_cast<time_t>(sec.count()), static_cast<long>((duration - sec).count())};
    // A racing signal changes the expected word, so FUTEX_WAIT returns
    // immediately. Interrupts and spurious wakes also retry the whole set.
    return syscall(SYS_futex, &shared->sequence, FUTEX_WAIT, expected, &ts, nullptr, 0) == 0 ||
           errno == EAGAIN || errno == EINTR || errno == ETIMEDOUT || failure();
#endif
}
} // namespace ra2::sync
