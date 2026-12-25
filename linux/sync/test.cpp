// SPDX-License-Identifier: GPL-3.0-or-later
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/thread_policy.h>
#include <pthread.h>
#else
#include <sys/resource.h>
#endif
#include <thread>
#include <windows.h>
#include <mmsystem.h>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {
// Construct before the first timer call. The engine's global timer also
// releases a period during static destruction, after main has returned.
struct LatePeriod {
    bool active = false;
    ~LatePeriod()
    {
        if (active && timeEndPeriod(13) != TIMERR_NOERROR) std::abort();
    }
} late_period;

struct Job {
    HANDLE gate, mutex, started;
    DWORD id = 0;
#ifdef __APPLE__
    thread_t native = MACH_PORT_NULL;
#endif
    bool passed = false;
};

DWORD WINAPI run(void *arg)
{
    auto &job = *static_cast<Job *>(arg);
    job.id = GetCurrentThreadId();
#ifdef __APPLE__
    job.native = pthread_mach_thread_np(pthread_self());
#endif
    bool locked = !ReleaseMutex(job.mutex) && GetLastError() == ERROR_NOT_OWNER &&
                  WaitForSingleObject(job.mutex, 0) == WAIT_TIMEOUT;
    SetEvent(job.started);
    HANDLE both[]{job.gate, job.mutex};
    if (WaitForMultipleObjects(2, both, TRUE, 2000) == WAIT_OBJECT_0)
        job.passed = locked;
    // Exit without releasing the mutex.
    return 0;
}

struct Callback {
    HANDLE ready, resume;
    std::atomic<unsigned> ticks{0};
    std::atomic<UINT> timer{0};
};

void CALLBACK tick(UINT timer, UINT, DWORD_PTR data, DWORD_PTR, DWORD_PTR)
{
    auto &state = *reinterpret_cast<Callback *>(data);
    state.timer = timer;
    if (++state.ticks == 3)
        SetEvent(state.ready);
}

void CALLBACK block(UINT, UINT, DWORD_PTR data, DWORD_PTR, DWORD_PTR)
{
    auto &state = *reinterpret_cast<Callback *>(data);
    SetEvent(state.ready);
    if (WaitForSingleObject(state.resume, 2000) == WAIT_OBJECT_0)
        ++state.ticks;
}

void CALLBACK cancel_self(UINT id, UINT, DWORD_PTR data, DWORD_PTR, DWORD_PTR)
{
    auto &state = *reinterpret_cast<Callback *>(data);
    if (timeKillEvent(id) == TIMERR_NOERROR)
        SetEvent(state.ready);
}
} // namespace

int main()
{
    CHECK(timeBeginPeriod(13) == TIMERR_NOERROR);
    late_period.active = true;
    std::string suffix = std::to_string(std::random_device{}());
    std::string event_name = "sync-event-" + suffix, lock_name = "sync-lock-" + suffix;
    CHECK(!OpenEventA(EVENT_ALL_ACCESS, FALSE, event_name.c_str()) && GetLastError() == ERROR_FILE_NOT_FOUND);
    HANDLE e = CreateEventA(nullptr, FALSE, TRUE, event_name.c_str());
    HANDLE copy = OpenEventA(EVENT_ALL_ACCESS, FALSE, event_name.c_str());
    HANDLE manual = CreateEventA(nullptr, TRUE, FALSE, nullptr);
    CHECK(e && copy && manual && e != copy);
    CHECK(!CreateMutexA(nullptr, FALSE, event_name.c_str()) && GetLastError() == ERROR_INVALID_HANDLE);
    HANDLE list[]{manual, copy};
    CHECK(WaitForMultipleObjects(2, list, TRUE, 2) == WAIT_TIMEOUT);
    CHECK(WaitForMultipleObjects(2, list, FALSE, 0) == WAIT_OBJECT_0 + 1);
    CHECK(WaitForSingleObject(e, 0) == WAIT_TIMEOUT);
    CHECK(SetEvent(e) && SetEvent(manual));
    CHECK(WaitForMultipleObjects(2, list, TRUE, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(copy, 0) == WAIT_TIMEOUT);
    CHECK(WaitForSingleObject(manual, 0) == WAIT_OBJECT_0 && ResetEvent(manual));
    CHECK(WaitForSingleObject(manual, 0) == WAIT_TIMEOUT);
    CHECK(!ReleaseMutex(e) && GetLastError() == ERROR_INVALID_HANDLE);
    CHECK(WaitForMultipleObjects(0, list, FALSE, 0) == WAIT_FAILED);
    CHECK(CloseHandle(copy) && CloseHandle(e));
    CHECK(!OpenEventA(EVENT_ALL_ACCESS, FALSE, event_name.c_str()));
    CHECK(!SetEvent(e) && GetLastError() == ERROR_INVALID_HANDLE);

    HANDLE mutex = CreateMutexA(nullptr, TRUE, lock_name.c_str());
    HANDLE same = CreateMutexA(nullptr, FALSE, lock_name.c_str());
    CHECK(mutex && same && GetLastError() == ERROR_ALREADY_EXISTS);
    CHECK(WaitForSingleObject(same, 0) == WAIT_OBJECT_0);
    Job job{manual, OpenMutexA(MUTEX_ALL_ACCESS, FALSE, lock_name.c_str()),
            CreateEventA(nullptr, FALSE, FALSE, nullptr)};
    DWORD id = 0;
    CHECK(!CreateThread(nullptr, 0, run, &job, CREATE_SUSPENDED, &id));
    HANDLE thread = CreateThread(nullptr, 4096, run, &job, 0, &id);
    CHECK(thread && WaitForSingleObject(job.started, 2000) == WAIT_OBJECT_0);
    CHECK(id && id == job.id && id != GetCurrentThreadId());
    CHECK(!SetThreadPriority(thread, 3) && GetLastError() == ERROR_INVALID_PARAMETER);
#ifdef __APPLE__
    CHECK(SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL));
    thread_precedence_policy_data_t policy{};
    mach_msg_type_number_t policy_count = THREAD_PRECEDENCE_POLICY_COUNT;
    boolean_t defaults = false;
    CHECK(thread_policy_get(job.native, THREAD_PRECEDENCE_POLICY,
                            reinterpret_cast<thread_policy_t>(&policy), &policy_count, &defaults) == KERN_SUCCESS);
    CHECK(policy.importance == THREAD_PRIORITY_BELOW_NORMAL);
#else
    if (getpriority(PRIO_PROCESS, id) <= 1) {
        CHECK(SetThreadPriority(thread, THREAD_PRIORITY_BELOW_NORMAL));
        CHECK(getpriority(PRIO_PROCESS, id) == 1);
    }
#endif
    CHECK(ReleaseMutex(same) && SetEvent(manual));
    CHECK(WaitForSingleObject(thread, 5) == WAIT_TIMEOUT);
    CHECK(ReleaseMutex(mutex));
    CHECK(WaitForSingleObject(thread, 2000) == WAIT_OBJECT_0 && job.passed);
    CHECK(WaitForSingleObject(thread, 0) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(mutex, 0) == WAIT_ABANDONED_0);
    CHECK(ReleaseMutex(mutex) && !ReleaseMutex(mutex));
    CHECK(CloseHandle(thread) && CloseHandle(job.started) && CloseHandle(job.mutex));
    CHECK(CloseHandle(mutex) && CloseHandle(same));

    mutex = CreateMutexA(nullptr, FALSE, nullptr);
    CHECK(mutex);
    std::thread owner([&] { WaitForSingleObject(mutex, 0); });
    owner.join();
    CHECK(WaitForSingleObject(mutex, 0) == WAIT_ABANDONED_0);
    CHECK(ReleaseMutex(mutex) && CloseHandle(mutex));

    CRITICAL_SECTION section;
    InitializeCriticalSection(&section);
    int total = 0;
    auto count = [&] {
        for (int i = 0; i < 10000; ++i) {
            EnterCriticalSection(&section);
            EnterCriticalSection(&section);
            ++total;
            LeaveCriticalSection(&section);
            LeaveCriticalSection(&section);
        }
    };
    std::thread other(count);
    count();
    other.join();
    CHECK(total == 20000);
    DeleteCriticalSection(&section);

    LARGE_INTEGER start, end, frequency;
    CHECK(QueryPerformanceFrequency(&frequency) && frequency.QuadPart == 1000000);
    CHECK(QueryPerformanceCounter(&start));
    DWORD now = GetTickCount();
    Sleep(0);
    Sleep(8);
    CHECK(timeGetTime() - now >= 7);
    CHECK(QueryPerformanceCounter(&end) && end.QuadPart - start.QuadPart >= 7000);
    CHECK(timeBeginPeriod(0) == TIMERR_NOCANDO && timeEndPeriod(3) == TIMERR_NOCANDO);
    CHECK(timeBeginPeriod(1) == TIMERR_NOERROR && timeBeginPeriod(1) == TIMERR_NOERROR);
    CHECK(timeEndPeriod(1) == TIMERR_NOERROR && timeEndPeriod(1) == TIMERR_NOERROR);
    CHECK(timeEndPeriod(1) == TIMERR_NOCANDO);

    Callback context{CreateEventA(nullptr, FALSE, FALSE, nullptr), manual};
    DWORD_PTR data = reinterpret_cast<DWORD_PTR>(&context);
    const UINT periodic = TIME_PERIODIC | TIME_KILL_SYNCHRONOUS;
    CHECK(!timeSetEvent(0, 1, tick, data, periodic));
    CHECK(!timeSetEvent(3, 1, tick, data, TIME_CALLBACK_EVENT_PULSE));
    UINT timer = timeSetEvent(3, 1, tick, data, periodic);
    CHECK(timer && WaitForSingleObject(context.ready, 2000) == WAIT_OBJECT_0);
    CHECK(context.timer == timer && timeKillEvent(timer) == TIMERR_NOERROR);
    unsigned stopped = context.ticks;
    Sleep(12);
    CHECK(context.ticks == stopped && timeKillEvent(timer) == TIMERR_NOCANDO);
    CHECK(timeSetEvent(3, 1, cancel_self, data, periodic));
    CHECK(WaitForSingleObject(context.ready, 2000) == WAIT_OBJECT_0);

    CHECK(ResetEvent(manual));
    timer = timeSetEvent(3, 1, block, data, periodic);
    CHECK(timer && WaitForSingleObject(context.ready, 2000) == WAIT_OBJECT_0);
    std::thread resume([&] { Sleep(6); SetEvent(manual); });
    CHECK(timeKillEvent(timer) == TIMERR_NOERROR);
    CHECK(context.ticks == stopped + 1);
    resume.join();
    CHECK(timeSetEvent(2, 1, reinterpret_cast<LPTIMECALLBACK>(context.ready), 0, TIME_CALLBACK_EVENT_SET));
    CHECK(WaitForSingleObject(context.ready, 2000) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(context.ready, 8) == WAIT_TIMEOUT);
    CHECK(CloseHandle(context.ready) && CloseHandle(manual));
}
