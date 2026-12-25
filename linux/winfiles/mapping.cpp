// SPDX-License-Identifier: GPL-3.0-or-later
#include "detail.h"
#include "descriptors.h"
#include <fcntl.h>
#include <mutex>
#include <sys/mman.h>
#include <unordered_map>

using namespace ra2::winfiles;

namespace
{
struct Mapping final : ra2::platform::Handle {
    Descriptor file;
    std::uint64_t length;
    DWORD protection;
};

std::mutex guard;
std::unordered_map<const void *, std::size_t> views;

std::uint64_t offset(DWORD high, DWORD low) { return (std::uint64_t(high) << 32) | low; }

void *failure(DWORD code)
{
    error(code);
    return nullptr;
}
} // namespace

// Unnamed mappings are local to the native process. A foreign process's
// HANDLE cannot be used as a file descriptor or a pointer in this process.
extern "C" HANDLE WINAPI CreateFileMappingA(HANDLE key, LPSECURITY_ATTRIBUTES, DWORD protection,
                                            DWORD high, DWORD low, LPCSTR name)
{
    if (name || (protection != PAGE_READONLY && protection != PAGE_READWRITE &&
                 protection != PAGE_WRITECOPY))
        return failure(ERROR_NOT_SUPPORTED);
    auto mapping = std::make_shared<Mapping>();
    mapping->length = offset(high, low);
    mapping->protection = protection;
    if (mapping->length > INT64_MAX)
        return failure(ERROR_INVALID_PARAMETER);

    if (key == INVALID_HANDLE_VALUE) {
        if (!mapping->length)
            return failure(ERROR_INVALID_PARAMETER);
        mapping->file.fd = ra2::files::anonymous_file("ra2");
        if (mapping->file.fd < 0 || ftruncate(mapping->file.fd, mapping->length))
            return failure(system_error());
    } else {
        auto file = ra2::platform::lookup<ra2::platform::FileHandle>(key);
        if (!file)
            return nullptr;
        int fd = file->descriptor();
        struct stat st;
        if (fstat(fd, &st))
            return failure(system_error());
        const auto mode = fcntl(fd, F_GETFL) & O_ACCMODE;
        if (mode == O_WRONLY || (mode != O_RDWR && protection == PAGE_READWRITE))
            return failure(ERROR_ACCESS_DENIED);
        if (!mapping->length)
            mapping->length = st.st_size;
        if (!mapping->length)
            return failure(ERROR_FILE_INVALID);
        if (mapping->length > std::uint64_t(st.st_size)) {
            if (protection != PAGE_READWRITE)
                return failure(ERROR_ACCESS_DENIED);
            if (ftruncate(fd, mapping->length))
                return failure(system_error());
        }
        mapping->file.fd = fcntl(fd, F_DUPFD_CLOEXEC, 0);
        if (mapping->file.fd < 0)
            return failure(system_error());
    }
    return ra2::platform::publish(mapping);
}

extern "C" LPVOID WINAPI MapViewOfFileEx(HANDLE key, DWORD access, DWORD high, DWORD low,
                                         SIZE_T count, LPVOID address)
{
    auto mapping = ra2::platform::lookup<Mapping>(key);
    if (!mapping)
        return nullptr;
    auto start = offset(high, low);
    if (start >= mapping->length || count > mapping->length - start)
        return failure(ERROR_INVALID_PARAMETER);
    if (start % 65536 || reinterpret_cast<std::uintptr_t>(address) % 65536)
        return failure(ERROR_MAPPED_ALIGNMENT);
    if (!count) {
        if (mapping->length - start > SIZE_MAX)
            return failure(ERROR_NOT_ENOUGH_MEMORY);
        count = static_cast<SIZE_T>(mapping->length - start);
    }
    int flags = MAP_SHARED;
    int prot = PROT_READ;
    switch (access) {
    case FILE_MAP_READ:
        break;
    case FILE_MAP_COPY:
        flags = MAP_PRIVATE;
        prot |= PROT_WRITE;
        break;
    case FILE_MAP_WRITE:
    case FILE_MAP_WRITE | FILE_MAP_READ:
    case FILE_MAP_ALL_ACCESS:
        if (mapping->protection != PAGE_READWRITE)
            return failure(ERROR_ACCESS_DENIED);
        prot |= PROT_WRITE;
        break;
    default:
        return failure(ERROR_NOT_SUPPORTED);
    }
#ifdef MAP_FIXED_NOREPLACE
    if (address)
        flags |= MAP_FIXED_NOREPLACE;
#endif
    // Without MAP_FIXED_NOREPLACE the address is a hint. Reject an
    // alternate mapping below without ever overwriting another view.
    void *base = mmap(address, count, prot, flags, mapping->file.fd, start);
    if (base == MAP_FAILED)
        return failure(errno == EEXIST ? ERROR_INVALID_ADDRESS : system_error());
    if (address && address != base) {
        munmap(base, count);
        return failure(ERROR_INVALID_ADDRESS);
    }
    const std::lock_guard<std::mutex> lock(guard);
    try {
        views.emplace(base, count);
    } catch (const std::bad_alloc &) {
        munmap(base, count);
        return failure(ERROR_NOT_ENOUGH_MEMORY);
    }
    return base;
}

extern "C" BOOL WINAPI UnmapViewOfFile(LPCVOID base)
{
    const std::lock_guard<std::mutex> lock(guard);
    auto it = views.find(base);
    if (it == views.end())
        return error(ERROR_INVALID_ADDRESS);
    if (munmap(const_cast<void *>(base), it->second))
        return error(system_error());
    views.erase(it);
    return TRUE;
}
