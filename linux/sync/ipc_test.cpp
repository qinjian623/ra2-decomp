// SPDX-License-Identifier: GPL-3.0-or-later
#include <cerrno>
#include <cstdio>
#include <random>
#include <spawn.h>
#ifdef __APPLE__
#include <crt_externs.h>
#endif
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <windows.h>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "%d: %s (error %u)\n", __LINE__, #expr, \
    unsigned(GetLastError())); return 1; } } while (false)

namespace {
constexpr DWORD timeout = 3000;
constexpr int rounds = 32;
char *executable;

struct Names {
    std::string prefix;
    std::string gate = prefix + "-manual", request = prefix + "-request", reply = prefix + "-reply";
    std::string lock = prefix + "-lock", orphan = prefix + "-orphan";
};

struct Child {
    pid_t pid = -1;

    bool spawn(Names &names, const char *mode)
    {
        char *args[]{executable, names.prefix.data(), const_cast<char *>(mode), nullptr};
#ifdef __APPLE__
        auto env = *_NSGetEnviron();
#else
        auto env = environ;
#endif
        return posix_spawnp(&pid, executable, nullptr, nullptr, args, env) == 0;
    }

    bool finish()
    {
        if (pid <= 0)
            return false;
        int status = 0;
        pid_t result;
        do {
            result = waitpid(pid, &status, 0);
        } while (result < 0 && errno == EINTR);
        pid = -1;
        return result > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
    }

    ~Child() { finish(); }
};

int child(const Names &names, bool abrupt)
{
    HANDLE request = OpenEventA(EVENT_ALL_ACCESS, FALSE, names.request.c_str());
    HANDLE reply = OpenEventA(EVENT_ALL_ACCESS, FALSE, names.reply.c_str());
    HANDLE same = CreateMutexA(nullptr, TRUE, names.lock.c_str());
    CHECK(same && GetLastError() == ERROR_ALREADY_EXISTS);
    HANDLE lock = OpenMutexA(MUTEX_ALL_ACCESS, FALSE, names.lock.c_str());
    CHECK(request && reply && lock);
    if (abrupt) {
        CHECK(WaitForSingleObject(lock, 0) == WAIT_OBJECT_0);
        CHECK(CreateEventA(nullptr, TRUE, TRUE, names.orphan.c_str()));
        CHECK(SetEvent(reply) && WaitForSingleObject(request, timeout) == WAIT_OBJECT_0);
        Sleep(30);
        _exit(0); // Skip all C++ and handle cleanup while holding the mutex.
    }

    // Conflicting initial flags must leave the parent's state unchanged.
    HANDLE gate = CreateEventA(nullptr, FALSE, TRUE, names.gate.c_str());
    CHECK(gate && GetLastError() == ERROR_ALREADY_EXISTS);
    CHECK(!OpenMutexA(MUTEX_ALL_ACCESS, FALSE, names.gate.c_str()) && GetLastError() == ERROR_INVALID_HANDLE);
    CHECK(!ReleaseMutex(same) && GetLastError() == ERROR_NOT_OWNER);
    CHECK(WaitForSingleObject(gate, 0) == WAIT_TIMEOUT && SetEvent(reply));
    CHECK(WaitForSingleObject(gate, timeout) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(gate, 0) == WAIT_OBJECT_0 && ResetEvent(gate));

    // The parent still owns one recursive level. A timed-out wait-all must
    // neither consume the request nor take ownership of the mutex.
    HANDLE both[]{request, lock};
    CHECK(WaitForMultipleObjects(2, both, TRUE, 5) == WAIT_TIMEOUT);
    CHECK(SetEvent(reply));
    CHECK(WaitForMultipleObjects(2, both, TRUE, timeout) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(request, 0) == WAIT_TIMEOUT);
    CHECK(WaitForSingleObject(same, 0) == WAIT_OBJECT_0);
    CHECK(ReleaseMutex(lock) && ReleaseMutex(same) && SetEvent(reply));
    for (int i = 0; i < rounds; ++i) {
        CHECK(WaitForSingleObject(request, timeout) == WAIT_OBJECT_0);
        CHECK(SetEvent(reply));
    }
    CHECK(CloseHandle(lock) && CloseHandle(same) && CloseHandle(gate));
    CHECK(CloseHandle(request) && CloseHandle(reply));
    return 0;
}
} // namespace

int main(int argc, char **argv)
{
    executable = argv[0];
    if (argc == 3)
        return child(Names{argv[1]}, std::string(argv[2]) == "abrupt");

    Names names{"sync-ipc-" + std::to_string(getpid()) + "-" + std::to_string(std::random_device{}())};
    HANDLE gate = CreateEventA(nullptr, TRUE, FALSE, names.gate.c_str());
    HANDLE request = CreateEventA(nullptr, FALSE, FALSE, names.request.c_str());
    HANDLE reply = CreateEventA(nullptr, FALSE, FALSE, names.reply.c_str());
    HANDLE lock = CreateMutexA(nullptr, TRUE, names.lock.c_str());
    CHECK(request && reply && gate && lock && GetLastError() == ERROR_SUCCESS);
    CHECK(WaitForSingleObject(lock, 0) == WAIT_OBJECT_0);
    Child peer;
    CHECK(peer.spawn(names, "orderly"));
    CHECK(WaitForSingleObject(reply, timeout) == WAIT_OBJECT_0);
    // The child keeps this name alive when the parent drops its last handle.
    CHECK(CloseHandle(request));
    request = OpenEventA(EVENT_ALL_ACCESS, FALSE, names.request.c_str());
    CHECK(request && ReleaseMutex(lock) && SetEvent(request) && SetEvent(gate));
    CHECK(WaitForSingleObject(reply, timeout) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(gate, 0) == WAIT_TIMEOUT && ReleaseMutex(lock));
    CHECK(WaitForSingleObject(reply, timeout) == WAIT_OBJECT_0);

    HANDLE local = CreateEventA(nullptr, FALSE, FALSE, nullptr);
    HANDLE mixed[]{local, reply};
    for (int i = 0; i < rounds; ++i) {
        CHECK(SetEvent(request));
        CHECK(WaitForMultipleObjects(2, mixed, FALSE, timeout) == WAIT_OBJECT_0 + 1);
        CHECK(WaitForSingleObject(reply, 0) == WAIT_TIMEOUT);
    }
    CHECK(peer.finish());
    std::thread signal_local([&] { Sleep(5); SetEvent(local); });
    DWORD result = WaitForMultipleObjects(2, mixed, FALSE, timeout);
    signal_local.join();
    CHECK(result == WAIT_OBJECT_0);

    CHECK(peer.spawn(names, "abrupt"));
    CHECK(WaitForSingleObject(reply, timeout) == WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(lock, 0) == WAIT_TIMEOUT);
    CHECK(SetEvent(local) && SetEvent(request));
    HANDLE both[]{local, lock};
    CHECK(WaitForMultipleObjects(2, both, TRUE, timeout) == WAIT_ABANDONED_0 + 1);
    CHECK(WaitForSingleObject(local, 0) == WAIT_TIMEOUT);
    CHECK(ReleaseMutex(lock) && peer.finish());
    CHECK(!OpenEventA(EVENT_ALL_ACCESS, FALSE, names.orphan.c_str()) && GetLastError() == ERROR_FILE_NOT_FOUND);
    HANDLE fresh = CreateMutexA(nullptr, FALSE, names.orphan.c_str());
    CHECK(fresh && GetLastError() == ERROR_SUCCESS && CloseHandle(fresh));
    CHECK(CloseHandle(lock) && CloseHandle(gate) && CloseHandle(local));
    CHECK(CloseHandle(request) && CloseHandle(reply));
    CHECK(!OpenMutexA(MUTEX_ALL_ACCESS, FALSE, names.lock.c_str()) && GetLastError() == ERROR_FILE_NOT_FOUND);
}
