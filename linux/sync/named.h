// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <chrono>
#include <cstdint>
#include <limits.h>

namespace ra2::sync {
// The same state is used by private handles and by slots in shared memory.
struct Value {
    std::uint32_t tid, depth;
    bool manual, signalled, abandoned;
};

// Each open file description keeps either a name or an owning thread alive.
// Closing it, including on process death, drops its record lock.
struct Lease {
    Lease() = default;
    Lease(const Lease &) = delete;
    Lease &operator=(const Lease &) = delete;
    ~Lease();
    void reset();
    explicit operator bool() const { return fd >= 0; }
    int fd = -1;
};

class Registry {
    struct Shared;
    Shared *shared = nullptr;
    int fd = -1;
    char path[PATH_MAX]{};

    bool lock();
    void unlock();
    bool lease(Lease &handle, unsigned key);
    bool live(unsigned key) const;

public:
    ~Registry();

    // Always take the local state lock before this cross-process lock.
    class Guard {
        Registry *registry;
        bool locked;

    public:
        explicit Guard(Registry *r) : registry(r), locked(!r || r->lock()) {}
        Guard(const Guard &) = delete;
        Guard &operator=(const Guard &) = delete;
        ~Guard() { if (registry && locked) registry->unlock(); }
        explicit operator bool() const { return locked; }
    };

    Value *open(Lease &handle, const char *name, bool mutex, bool create, bool &created);
    bool register_owner(Lease &owner, std::uint32_t tid);
    bool owner_alive(std::uint32_t tid) const;

    std::uint32_t sequence() const;
    void wake();
    bool wait(std::uint32_t sequence, std::chrono::nanoseconds duration);
};
} // namespace ra2::sync
