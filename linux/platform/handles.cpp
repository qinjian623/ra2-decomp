// SPDX-License-Identifier: GPL-3.0-or-later
#include "handles.h"
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <windows.h>

namespace
{
struct Handles {
    std::mutex guard;
    std::uintptr_t serial = 0;
    std::unordered_map<void *, std::shared_ptr<ra2::platform::Handle>> objects;
};

Handles &table()
{
    static Handles all;
    return all;
}
thread_local DWORD last_error;
} // namespace

extern "C" DWORD WINAPI GetLastError() { return last_error; }
extern "C" void WINAPI SetLastError(DWORD value) { last_error = value; }

namespace ra2::platform
{
void invalid_handle() { SetLastError(ERROR_INVALID_HANDLE); }

void *publish(std::shared_ptr<Handle> value)
{
    if (value) {
        auto &t = table();
        const std::lock_guard<std::mutex> lock(t.guard);
        // Do not recycle handles, even when the same object is reopened.
        if (t.serial < UINTPTR_MAX / 4 - 1) {
            void *key = reinterpret_cast<void *>(++t.serial * 4);
            try {
                t.objects.emplace(key, value);
                return key;
            } catch (const std::bad_alloc &) {
            }
        }
    }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return nullptr;
}

std::shared_ptr<Handle> find_handle(void *key)
{
    auto &t = table();
    const std::lock_guard<std::mutex> lock(t.guard);
    auto it = t.objects.find(key);
    return it == t.objects.end() ? nullptr : it->second;
}
} // namespace ra2::platform

extern "C" BOOL WINAPI CloseHandle(HANDLE key)
{
    auto &t = table();
    std::shared_ptr<ra2::platform::Handle> ref;
    {
        const std::lock_guard<std::mutex> lock(t.guard);
        auto it = t.objects.find(key);
        if (it == t.objects.end()) {
            ra2::platform::invalid_handle();
            return FALSE;
        }
        ref = std::move(it->second);
        t.objects.erase(it);
    }
    return TRUE;
}
