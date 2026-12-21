// SPDX-License-Identifier: GPL-3.0-or-later
#include "handles.h"
#include <thread>
#include <windows.h>

struct A : ra2::platform::Handle {};
struct B : ra2::platform::Handle {};
int main()
{
    using namespace ra2::platform;
    auto object = std::make_shared<A>();
    std::weak_ptr<A> alive = object;
    auto first = publish(object);
    auto second = publish(std::move(object));
    if (!first || !second || first == second || lookup<B>(first) ||
        GetLastError() != ERROR_INVALID_HANDLE)
        return 1;
    auto used = lookup<A>(first);
    if (!used || !CloseHandle(first) || CloseHandle(first) || lookup<A>(first))
        return 2;
    SetLastError(42);
    std::thread other([&] {
        CloseHandle(second);
        SetLastError(9);
    });
    other.join();
    if (GetLastError() != 42 || alive.expired() || lookup<A>(second))
        return 3;
    used.reset();
    return !alive.expired();
}
