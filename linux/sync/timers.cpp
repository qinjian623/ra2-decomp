// SPDX-License-Identifier: GPL-3.0-or-later
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <limits>
#include <map>
#include <mutex>
#include <sched.h>
#include <system_error>
#include <thread>
#include <unistd.h>
#include <windows.h>
#include <mmsystem.h>

namespace {
using namespace std::chrono;
using Clock = steady_clock;

// The monotonic clock already provides the resolution reported by clock_getres.
// Game globals can call timeEndPeriod during teardown, after a function-local
// std::mutex would have been destroyed. These independent counters need no
// destructor and do not publish any other data.
MMRESULT period(UINT ms, bool begin)
{
    static std::array<std::atomic<unsigned>, 65536> requests{};
    if (ms == 0 || ms >= requests.size())
        return TIMERR_NOCANDO;
    if (begin) {
        timespec res;
        if (clock_getres(CLOCK_MONOTONIC, &res) != 0 ||
            seconds(res.tv_sec) + nanoseconds(res.tv_nsec) > milliseconds(ms))
            return TIMERR_NOCANDO;
    }
    auto &count = requests[ms];
    auto value = count.load(std::memory_order_relaxed);
    do {
        if (begin ? value == std::numeric_limits<unsigned>::max() : value == 0)
            return TIMERR_NOCANDO;
    } while (!count.compare_exchange_weak(value, begin ? value + 1 : value - 1,
                                           std::memory_order_relaxed));
    return TIMERR_NOERROR;
}

struct Timer {
    Clock::time_point next;
    milliseconds interval;
    LPTIMECALLBACK callback;
    DWORD_PTR user;
    UINT flags;
};

class Timers {
    std::mutex lock;
    std::condition_variable changed;
    std::map<UINT, Timer> timers;
    UINT serial = 0;
    UINT running = 0;
    bool stopping = false;
    std::thread worker;

    void serve()
    {
        std::unique_lock guard(lock);
        while (!stopping) {
            if (timers.empty()) {
                changed.wait(guard);
                continue;
            }
            auto earliest = timers.begin();
            for (auto it = timers.begin(); it != timers.end(); ++it)
                if (it->second.next < earliest->second.next)
                    earliest = it;
            const auto due = earliest->second.next;
            if (due > Clock::now()) {
                changed.wait_until(guard, due);
                continue;
            }
            // Copy before unlocking. A callback may cancel its own timer,
            // start another timer or signal a game event.
            const Timer timer = earliest->second;
            const UINT id = running = earliest->first;
            guard.unlock();
            if (timer.flags & TIME_CALLBACK_EVENT_SET)
                SetEvent(reinterpret_cast<HANDLE>(timer.callback));
            else
                timer.callback(id, 0, timer.user, 0, 0);
            guard.lock();
            auto live = timers.find(id);
            if (live != timers.end()) {
                if (timer.flags & TIME_PERIODIC) {
                    auto elapsed = Clock::now() - due;
                    // Skip missed periods without accumulating callback time.
                    live->second.next = due + (elapsed / timer.interval + 1) * timer.interval;
                } else {
                    timers.erase(live);
                }
            }
            running = 0;
            changed.notify_all();
        }
    }

public:
    ~Timers()
    {
        {
            std::lock_guard guard(lock);
            stopping = true;
            changed.notify_all();
        }
        if (worker.joinable())
            worker.join();
    }

    MMRESULT start(UINT delay, LPTIMECALLBACK callback, DWORD_PTR user, UINT flags)
    {
        std::lock_guard guard(lock);
        if (stopping || serial == std::numeric_limits<UINT>::max())
            return 0;
        if (!worker.joinable())
            worker = std::thread(&Timers::serve, this);
        auto interval = milliseconds(delay);
        timers.emplace(++serial, Timer{Clock::now() + interval, interval, callback, user, flags});
        changed.notify_all();
        return serial;
    }

    MMRESULT cancel(UINT id)
    {
        std::unique_lock guard(lock);
        auto it = timers.find(id);
        if (it == timers.end())
            return TIMERR_NOCANDO;
        bool wait = (it->second.flags & TIME_KILL_SYNCHRONOUS) &&
                    std::this_thread::get_id() != worker.get_id();
        timers.erase(it);
        changed.notify_all();
        if (wait)
            changed.wait(guard, [&] { return running != id; });
        return TIMERR_NOERROR;
    }
};

Timers &timers()
{
    static Timers instance;
    return instance;
}
} // namespace

extern "C" {
DWORD WINAPI GetTickCount()
{
    timespec now;
#ifdef __APPLE__
    // Darwin CLOCK_MONOTONIC includes time spent asleep.
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
#else
    if (clock_gettime(CLOCK_BOOTTIME, &now) != 0)
#endif
        return 0;
    return DWORD(now.tv_sec) * 1000u + DWORD(now.tv_nsec / 1000000);
}

DWORD WINAPI timeGetTime() { return GetTickCount(); }

BOOL WINAPI QueryPerformanceFrequency(LARGE_INTEGER *result)
{
    if (!result) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    result->QuadPart = 1000000;
    return TRUE;
}

BOOL WINAPI QueryPerformanceCounter(LARGE_INTEGER *result)
{
    timespec now;
    if (!result || clock_gettime(CLOCK_MONOTONIC, &now) != 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    result->QuadPart = now.tv_sec * 1000000LL + now.tv_nsec / 1000;
    return TRUE;
}

void WINAPI Sleep(DWORD ms)
{
    if (ms == 0) {
        sched_yield();
        return;
    }
    if (ms == INFINITE) {
        for (;;)
            pause();
    }
    timespec remaining{static_cast<time_t>(ms / 1000), static_cast<long>(ms % 1000) * 1000000L};
    while (nanosleep(&remaining, &remaining) < 0 && errno == EINTR) {}
}

MMRESULT WINAPI timeBeginPeriod(UINT ms) { return period(ms, true); }
MMRESULT WINAPI timeEndPeriod(UINT ms) { return period(ms, false); }

MMRESULT WINAPI timeSetEvent(UINT delay, UINT, LPTIMECALLBACK callback, DWORD_PTR user, UINT flags)
{
    constexpr UINT supported = TIME_PERIODIC | TIME_KILL_SYNCHRONOUS | TIME_CALLBACK_EVENT_SET;
    if (!delay || !callback || (flags & ~supported))
        return 0;
    try {
        return timers().start(delay, callback, user, flags);
    } catch (const std::bad_alloc &) {
        return 0;
    } catch (const std::system_error &) {
        return 0;
    }
}

MMRESULT WINAPI timeKillEvent(UINT id) { return timers().cancel(id); }
} // extern "C"
