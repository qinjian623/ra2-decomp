// SPDX-License-Identifier: GPL-3.0-or-later
#include "handles.h"
#include "named.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <new>
#include <pthread.h>
#include <string>
#include <sys/resource.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/thread_policy.h>
#else
#include <sys/syscall.h>
#endif
#include <unistd.h>
#include <vector>
#include <windows.h>

namespace {
using namespace ra2::platform;
using namespace ra2::sync;
using namespace std::chrono;

enum class Kind { Mutex, Event, Thread };

struct Sync : Handle {
    explicit Sync(Kind k) : kind(k) {}
    Kind kind;
    std::string name;
    Value local{};
    Value *data = &local;
    Lease lease;
#ifdef __APPLE__
    pthread_t native = nullptr;
#endif

    bool ready(DWORD caller, Registry &registry) const
    {
        if (kind != Kind::Mutex)
            return data->signalled;
        if (lease && data->tid && !registry.owner_alive(data->tid)) {
            *data = {};
            data->abandoned = true;
        }
        return !data->tid || data->tid == caller;
    }

    bool acquire(DWORD caller)
    {
        if (kind == Kind::Mutex) {
            data->tid = caller;
            ++data->depth;
            bool was_abandoned = data->abandoned;
            data->abandoned = false;
            return was_abandoned;
        }
        if (kind == Kind::Event && !data->manual)
            data->signalled = false;
        return false;
    }
};
using Ref = std::shared_ptr<Sync>;

// The lock protects the entire set of waitable objects. Waiting for all
// cannot consume an auto-reset event while another object is still busy.
struct State {
    std::mutex lock;
    std::condition_variable changed;
    std::vector<std::weak_ptr<Sync>> objects;
    Registry registry;

    void notify()
    {
        changed.notify_all();
        registry.wake();
    }
};

State &state()
{
    static State s;
    return s;
}

// Also release mutexes held by threads created outside CreateThread.
struct Ownership {
    DWORD tid = 0;
    Lease owner;
    void abandon(State &s)
    {
        owner.reset(); // Waiters on named mutexes now see a dead owner.
        for (auto &weak : s.objects) {
            auto p = weak.lock();
            if (p && p->kind == Kind::Mutex && p->local.tid == tid) {
                p->local = {};
                p->local.abandoned = true;
            }
        }
        tid = 0;
    }
    ~Ownership()
    {
        if (tid) {
            auto &s = state();
            std::lock_guard guard(s.lock);
            abandon(s);
            s.notify();
        }
    }
};
thread_local Ownership owned;

HANDLE named(Kind kind, const char *name, bool create, bool initial, bool manual)
{
    if (!create && (!name || !*name)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return nullptr;
    }
    try {
        auto &s = state();
        std::lock_guard guard(s.lock);
        auto &objects = s.objects;
        objects.erase(std::remove_if(objects.begin(), objects.end(),
                                      [](auto &p) { return p.expired(); }), objects.end());
        if (name && *name) {
            for (auto &weak : objects) {
                auto p = weak.lock();
                if (!p || p->name != name)
                    continue;
                if (p->kind != kind) {
                    SetLastError(ERROR_INVALID_HANDLE);
                    return nullptr;
                }
                if (create)
                    SetLastError(ERROR_ALREADY_EXISTS);
                return publish(p);
            }
        }
        auto p = std::make_shared<Sync>(kind);
        bool created = true;
        Registry::Guard shared(name && *name ? &s.registry : nullptr);
        if (!shared)
            return nullptr;
        if (name && *name) {
            p->name = name;
            p->data = s.registry.open(p->lease, name, kind == Kind::Mutex, create, created);
            if (!p->data)
                return nullptr;
        }
        if (created && kind == Kind::Mutex && initial) {
            DWORD tid = GetCurrentThreadId();
            if (p->lease && !s.registry.register_owner(owned.owner, tid))
                return nullptr;
            p->acquire(owned.tid = tid);
        }
        if (created && kind == Kind::Event) {
            p->data->manual = manual;
            p->data->signalled = initial;
        }
        if (kind == Kind::Mutex || !p->name.empty())
            objects.push_back(p);
        SetLastError(created ? ERROR_SUCCESS : ERROR_ALREADY_EXISTS);
        return publish(p);
    } catch (const std::bad_alloc &) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return nullptr;
    }
}

Ref object(HANDLE handle, Kind kind)
{
    auto p = lookup<Sync>(handle);
    if (p && p->kind == kind)
        return p;
    invalid_handle();
    return {};
}

BOOL signal(HANDLE handle, bool value)
{
    auto p = object(handle, Kind::Event);
    if (!p)
        return FALSE;
    auto &s = state();
    std::lock_guard guard(s.lock);
    Registry::Guard shared(p->lease ? &s.registry : nullptr);
    if (!shared)
        return FALSE;
    p->data->signalled = value;
    if (value)
        s.notify();
    return TRUE;
}

struct Start {
    Ref thread;
    LPTHREAD_START_ROUTINE routine;
    void *parameter;
};

void *worker(void *data)
{
    std::unique_ptr<Start> start(static_cast<Start *>(data));
    auto &s = state();
    Sync &thread = *start->thread;
    {
        std::lock_guard guard(s.lock);
        thread.local.tid = GetCurrentThreadId();
#ifdef __APPLE__
        thread.native = pthread_self();
#endif
        s.changed.notify_all();
    }
    start->routine(start->parameter);
    {
        std::lock_guard guard(s.lock);
        if (owned.tid)
            owned.abandon(s);
        thread.local.signalled = true;
        s.notify();
    }
    return nullptr;
}

bool security_supported(LPSECURITY_ATTRIBUTES attributes)
{
    if (!attributes || (!attributes->lpSecurityDescriptor && !attributes->bInheritHandle))
        return true;
    SetLastError(ERROR_NOT_SUPPORTED);
    return false;
}
} // namespace

extern "C" {
DWORD WINAPI GetCurrentThreadId()
{
#ifdef __APPLE__
    uint64_t id = 0;
    pthread_threadid_np(nullptr, &id);
    return static_cast<DWORD>(id);
#else
    return static_cast<DWORD>(syscall(SYS_gettid));
#endif
}

HANDLE WINAPI CreateEventA(LPSECURITY_ATTRIBUTES sa, BOOL manual, BOOL initial, LPCSTR name)
{
    return security_supported(sa) ? named(Kind::Event, name, true, initial, manual) : nullptr;
}

HANDLE WINAPI OpenEventA(DWORD, BOOL inherit, LPCSTR name)
{
    if (inherit) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return nullptr;
    }
    return named(Kind::Event, name, false, false, false);
}

BOOL WINAPI SetEvent(HANDLE h) { return signal(h, true); }
BOOL WINAPI ResetEvent(HANDLE h) { return signal(h, false); }

HANDLE WINAPI CreateMutexA(LPSECURITY_ATTRIBUTES sa, BOOL initial, LPCSTR name)
{
    return security_supported(sa) ? named(Kind::Mutex, name, true, initial, false) : nullptr;
}

HANDLE WINAPI OpenMutexA(DWORD, BOOL inherit, LPCSTR name)
{
    if (inherit) {
        SetLastError(ERROR_NOT_SUPPORTED);
        return nullptr;
    }
    return named(Kind::Mutex, name, false, false, false);
}

BOOL WINAPI ReleaseMutex(HANDLE h)
{
    auto p = object(h, Kind::Mutex);
    if (!p)
        return FALSE;
    auto &s = state();
    std::lock_guard guard(s.lock);
    Registry::Guard shared(p->lease ? &s.registry : nullptr);
    if (!shared)
        return FALSE;
    if (p->data->tid != GetCurrentThreadId() || (p->lease && !owned.owner)) {
        SetLastError(ERROR_NOT_OWNER);
        return FALSE;
    }
    if (!--p->data->depth) {
        p->data->tid = 0;
        s.notify();
    }
    return TRUE;
}

DWORD WINAPI WaitForMultipleObjects(DWORD count, const HANDLE *handles, BOOL all, DWORD timeout)
{
    if (!handles || !count || count > MAXIMUM_WAIT_OBJECTS) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return WAIT_FAILED;
    }
    std::array<Ref, MAXIMUM_WAIT_OBJECTS> items;
    bool named = false, named_mutex = false;
    for (DWORD i = 0; i < count; ++i) {
        if (!(items[i] = ra2::platform::lookup<Sync>(handles[i])))
            return WAIT_FAILED;
        if (items[i]->lease) {
            named = true;
            named_mutex |= items[i]->kind == Kind::Mutex;
        }
        for (DWORD j = 0; j < i; ++j) {
            if (items[j] == items[i]) {
                SetLastError(ERROR_INVALID_PARAMETER);
                return WAIT_FAILED;
            }
        }
    }
    DWORD caller = GetCurrentThreadId();
    auto &s = state();
    std::unique_lock guard(s.lock);
    DWORD next = 0;
    auto ready = [&] {
        for (next = 0; next < count; ++next) {
            if (items[next]->ready(caller, s.registry) != bool(all))
                return !all;
        }
        return bool(all);
    };
    auto acquire = [&]() -> DWORD {
        if (named_mutex && (all || (items[next]->kind == Kind::Mutex && items[next]->lease)) &&
            !s.registry.register_owner(owned.owner, caller))
            return WAIT_FAILED;
        DWORD result = WAIT_OBJECT_0 + (all ? 0 : next);
        for (DWORD i = all ? 0 : next; i < (all ? count : next + 1); ++i) {
            if (items[i]->kind == Kind::Mutex)
                owned.tid = caller;
            if (items[i]->acquire(caller) && result < WAIT_ABANDONED_0)
                result = WAIT_ABANDONED_0 + i;
        }
        return result;
    };
    if (!named) {
        if (timeout == INFINITE)
            s.changed.wait(guard, ready);
        else if (!s.changed.wait_for(guard, milliseconds(timeout), ready))
            return WAIT_TIMEOUT;
        return acquire();
    }
    const auto end = steady_clock::now() + milliseconds(timeout);
    for (;;) {
        std::uint32_t observed;
        {
            Registry::Guard shared(&s.registry);
            if (!shared)
                return WAIT_FAILED;
            observed = s.registry.sequence();
            if (ready())
                return acquire();
        }
        auto duration = timeout == INFINITE ? hours(24) : end - steady_clock::now();
        if (duration <= nanoseconds::zero())
            return WAIT_TIMEOUT;
        // A process that dies without running destructors cannot wake us.
        // Only waits containing a named mutex need to recheck its owner.
        if (named_mutex && duration > milliseconds(20))
            duration = milliseconds(20);
        guard.unlock();
        if (!s.registry.wait(observed, duration))
            return WAIT_FAILED;
        guard.lock();
    }
}

DWORD WINAPI WaitForSingleObject(HANDLE handle, DWORD timeout)
{
    return WaitForMultipleObjects(1, &handle, FALSE, timeout);
}

HANDLE WINAPI CreateThread(LPSECURITY_ATTRIBUTES sa, SIZE_T stack, LPTHREAD_START_ROUTINE routine,
                           void *arg, DWORD flags, DWORD *id)
{
    if (!routine || flags || !security_supported(sa)) {
        SetLastError(!routine ? ERROR_INVALID_PARAMETER : ERROR_NOT_SUPPORTED);
        return nullptr;
    }
    try {
        auto thread = std::make_shared<Sync>(Kind::Thread);
        auto start = std::make_unique<Start>(Start{thread, routine, arg});
        HANDLE handle = ra2::platform::publish(thread);
        if (!handle)
            return nullptr;
        pthread_attr_t attr;
        int err = pthread_attr_init(&attr);
        if (!err) {
            err = pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
            // Win32's 4 KiB request is the initial commit. Keep the native
            // default stack unless the requested allocation is larger.
            size_t reserved = 0;
            if (!err)
                err = pthread_attr_getstacksize(&attr, &reserved);
            if (!err && stack > reserved)
                err = pthread_attr_setstacksize(&attr, stack);
            if (!err) {
                pthread_t native;
                Start *data = start.release();
                err = pthread_create(&native, &attr, worker, data);
                if (err)
                    start.reset(data);
            }
            pthread_attr_destroy(&attr);
        }
        if (err) {
            CloseHandle(handle);
            SetLastError(err == EINVAL ? ERROR_INVALID_PARAMETER : ERROR_NOT_ENOUGH_MEMORY);
            return nullptr;
        }
        auto &s = state();
        std::unique_lock guard(s.lock);
        s.changed.wait(guard, [&] { return thread->local.tid != 0; });
        if (id)
            *id = thread->local.tid;
        return handle;
    } catch (const std::bad_alloc &) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return nullptr;
    }
}

BOOL WINAPI SetThreadPriority(HANDLE handle, int priority)
{
    auto p = object(handle, Kind::Thread);
    if (!p)
        return FALSE;
    if ((priority < -2 || priority > 2) &&
        priority != THREAD_PRIORITY_TIME_CRITICAL && priority != THREAD_PRIORITY_IDLE) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    auto &s = state();
    std::lock_guard guard(s.lock);
    if (p->local.signalled) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
#ifdef __APPLE__
    // Darwin setpriority(PRIO_PROCESS) would change every thread of a process.
    thread_precedence_policy_data_t policy{priority};
    auto result = thread_policy_set(pthread_mach_thread_np(p->native), THREAD_PRECEDENCE_POLICY,
                                    reinterpret_cast<thread_policy_t>(&policy),
                                    THREAD_PRECEDENCE_POLICY_COUNT);
    if (result != KERN_SUCCESS) {
        SetLastError(result == KERN_INVALID_ARGUMENT ? ERROR_INVALID_HANDLE : ERROR_ACCESS_DENIED);
#else
    if (setpriority(PRIO_PROCESS, p->local.tid, -priority) < 0) {
        SetLastError(errno == ESRCH ? ERROR_INVALID_HANDLE : ERROR_ACCESS_DENIED);
#endif
        return FALSE;
    }
    return TRUE;
}

void WINAPI InitializeCriticalSection(CRITICAL_SECTION *section)
{
    *section = {};
    section->LockSemaphore = new (std::nothrow) std::recursive_mutex;
    if (!section->LockSemaphore)
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
}

void WINAPI DeleteCriticalSection(CRITICAL_SECTION *section)
{
    delete static_cast<std::recursive_mutex *>(section->LockSemaphore);
    section->LockSemaphore = nullptr;
}

void WINAPI EnterCriticalSection(CRITICAL_SECTION *section)
{
    static_cast<std::recursive_mutex *>(section->LockSemaphore)->lock();
}

void WINAPI LeaveCriticalSection(CRITICAL_SECTION *section)
{
    static_cast<std::recursive_mutex *>(section->LockSemaphore)->unlock();
}
} // extern "C"
