// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>

namespace ra2::platform
{
struct Handle {
    virtual ~Handle() = default;
};

// Both the engine's native files and CreateFileA expose the descriptor to
// metadata calls such as GetFileTime, while retaining their own buffering.
struct FileHandle : Handle {
    virtual int descriptor() const = 0;
};

// Keep a reference across potentially blocking calls. Closing a handle makes
// the number immediately invalid but never frees an object still in use.
void *publish(std::shared_ptr<Handle> value);
std::shared_ptr<Handle> find_handle(void *handle);
void invalid_handle();
template <class T> std::shared_ptr<T> lookup(void *handle)
{
    auto ref = std::dynamic_pointer_cast<T>(find_handle(handle));
    if (!ref)
        invalid_handle();
    return ref;
}
} // namespace ra2::platform
