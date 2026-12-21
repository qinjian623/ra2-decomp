// SPDX-License-Identifier: GPL-3.0-or-later
#include "detail.h"
#include "optical.h"
#include "game_directory.h"
#include "../net/serial.h"

#include <algorithm>
#include <array>
#include <climits>
#include <fcntl.h>
#include <mutex>
#include <vector>

namespace ra2::winfiles
{
DWORD system_error(int value)
{
    switch (value) {
    case ENOENT:
        return ERROR_FILE_NOT_FOUND;
    case ENOTDIR:
        return ERROR_PATH_NOT_FOUND;
    case EACCES:
    case EPERM:
    case ELOOP:
    case EISDIR:
    case EROFS:
        return ERROR_ACCESS_DENIED;
    case EEXIST:
        return ERROR_ALREADY_EXISTS;
    case ENOSPC:
    case EDQUOT:
        return ERROR_DISK_FULL;
    case ENFILE:
    case EMFILE:
        return ERROR_TOO_MANY_OPEN_FILES;
    case EFBIG:
    case EOVERFLOW:
        return ERROR_FILE_TOO_LARGE;
    case ENOMEM:
        return ERROR_NOT_ENOUGH_MEMORY;
    case EBADF:
        return ERROR_INVALID_HANDLE;
    case ENAMETOOLONG:
        return ERROR_FILENAME_EXCED_RANGE;
    case EINVAL:
        return ERROR_INVALID_PARAMETER;
    default:
        return ERROR_GEN_FAILURE;
    }
}

constexpr std::int64_t epoch = 11644473600LL;
constexpr std::int64_t ticks = 10000000;

FILETIME file_time(timespec value)
{
    const std::uint64_t seconds = std::max<std::int64_t>(0, value.tv_sec + epoch);
    const auto t = seconds * ticks + value.tv_nsec / 100;
    return {static_cast<DWORD>(t), static_cast<DWORD>(t >> 32)};
}

timespec unix_time(const FILETIME *value)
{
    if (!value)
        return {0, UTIME_OMIT};
    std::uint64_t t = (std::uint64_t(value->dwHighDateTime) << 32) | value->dwLowDateTime;
    if (!t || t == UINT64_MAX)
        return {0, UTIME_OMIT};
    return {static_cast<time_t>(t / ticks) - epoch, static_cast<long>((t % ticks) * 100)};
}

struct DiskFile final : platform::FileHandle {
    Descriptor file;
    struct stat status{};
    DWORD access = 0;
    DWORD share = 0;
    int descriptor() const override { return file.fd; }
};

// Match Win32 sharing between handles opened by this process. A denied open
// must not truncate existing data, so check the inode before ftruncate.
std::mutex open_lock;
std::vector<std::weak_ptr<DiskFile>> opened;

bool share_allowed(const struct stat &st, DWORD access, DWORD share)
{
    opened.erase(std::remove_if(opened.begin(), opened.end(), [](auto &p) { return p.expired(); }),
                 opened.end());
    for (const auto &weak : opened) {
        auto other = weak.lock();
        if (!other || other->status.st_dev != st.st_dev || other->status.st_ino != st.st_ino)
            continue;
        if ((access & ~other->share) || (other->access & ~share))
            return false;
    }
    return true;
}

bool access_allowed(const std::shared_ptr<platform::FileHandle> &handle, DWORD operation)
{
    if (auto disk = std::dynamic_pointer_cast<DiskFile>(handle))
        return (disk->access & operation) != 0;
    int flags = fcntl(handle->descriptor(), F_GETFL);
    return flags >= 0 &&
           (flags & O_ACCMODE) != (operation == FILE_SHARE_READ ? O_WRONLY : O_RDONLY);
}
} // namespace ra2::winfiles

using namespace ra2::winfiles;
using ra2::platform::FileHandle;
using ra2::platform::lookup;

bool ra2::platform::set_game_directory(const char *directory)
{
    return files::set_root(directory) || error(system_error());
}

extern "C" HANDLE WINAPI CreateFileA(LPCSTR name, DWORD access, DWORD share, LPSECURITY_ATTRIBUTES,
                                     DWORD disposition, DWORD flags, HANDLE)
{
    auto failure = [](DWORD code) {
        error(code);
        return INVALID_HANDLE_VALUE;
    };
    if (disposition < CREATE_NEW || disposition > TRUNCATE_EXISTING)
        return failure(ERROR_INVALID_PARAMETER);
    if (ra2::serial::is_port(name)) {
        if (access != (GENERIC_READ | GENERIC_WRITE) || share || disposition != OPEN_EXISTING ||
            flags != FILE_FLAG_OVERLAPPED)
            return failure(ERROR_NOT_SUPPORTED);
        return ra2::serial::open(name);
    }
    if (flags & (FILE_FLAG_OVERLAPPED | FILE_FLAG_DELETE_ON_CLOSE | FILE_FLAG_NO_BUFFERING))
        return failure(ERROR_NOT_SUPPORTED);

    bool reading = access & (GENERIC_READ | GENERIC_ALL | FILE_READ_DATA);
    bool writing = access & (GENERIC_WRITE | GENERIC_ALL | FILE_WRITE_DATA);
    bool create =
        disposition == CREATE_NEW || disposition == CREATE_ALWAYS || disposition == OPEN_ALWAYS;
    bool truncate = disposition == CREATE_ALWAYS || disposition == TRUNCATE_EXISTING;
    if (writing && ra2::files::optical_path(name))
        return failure(ERROR_WRITE_PROTECT);
    if ((create || truncate) && !writing)
        return failure(ERROR_ACCESS_DENIED);
    ra2::files::Path path;
    const std::lock_guard<std::mutex> lock(open_lock);
    if (!ra2::files::ensure_root() || !path.resolve(name, create))
        return failure(system_error());

    auto file = std::make_shared<DiskFile>();
    int mode = O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
    mode |= writing ? (reading ? O_RDWR : O_WRONLY) : O_RDONLY;
    if (flags & FILE_FLAG_WRITE_THROUGH)
        mode |= O_SYNC;
    bool existing = true;
    if (create) {
        file->file.fd = openat(path.parent, path.leaf.c_str(), mode | O_CREAT | O_EXCL, 0666);
        if (file->file.fd >= 0)
            existing = false;
        else if (errno != EEXIST)
            return failure(system_error());
        else if (disposition == CREATE_NEW)
            return failure(ERROR_FILE_EXISTS);
    }
    if (existing)
        file->file.fd = openat(path.parent, path.leaf.c_str(), mode);
    int fd = file->descriptor();
    if (fd < 0 || fstat(fd, &file->status))
        return failure(system_error());
    if (!S_ISREG(file->status.st_mode) || (writing && file->status.st_nlink != 1) ||
        (writing && existing && !(file->status.st_mode & 0222)))
        return failure(ERROR_ACCESS_DENIED);
    file->access = (reading ? FILE_SHARE_READ : 0) | (writing ? FILE_SHARE_WRITE : 0);
    file->share = share;
    if (!share_allowed(file->status, file->access, share))
        return failure(ERROR_SHARING_VIOLATION);
    if (truncate && ftruncate(fd, 0))
        return failure(system_error());
    opened.push_back(file);
    auto handle = ra2::platform::publish(file);
    if (!handle)
        return INVALID_HANDLE_VALUE;
    SetLastError(create && existing ? ERROR_ALREADY_EXISTS : ERROR_SUCCESS);
    return handle;
}

extern "C" BOOL WINAPI ReadFile(HANDLE key, LPVOID buffer, DWORD size, LPDWORD count,
                                LPOVERLAPPED overlap)
{
    if (count)
        *count = 0;
    if (overlap)
        return ra2::serial::read(key, buffer, size, count, overlap);
    if (!count || (!buffer && size))
        return error(ERROR_INVALID_PARAMETER);
    auto file = lookup<FileHandle>(key);
    if (!file)
        return FALSE;
    if (!access_allowed(file, FILE_SHARE_READ))
        return error(ERROR_ACCESS_DENIED);
    while (*count < size) {
        auto n = read(file->descriptor(), static_cast<char *>(buffer) + *count,
                      std::min<DWORD>(size - *count, INT_MAX));
        if (n < 0 && errno == EINTR)
            continue;
        if (n < 0)
            return error(system_error());
        if (!n)
            break;
        *count += static_cast<DWORD>(n);
    }
    return TRUE;
}

extern "C" BOOL WINAPI WriteFile(HANDLE key, LPCVOID buffer, DWORD size, LPDWORD count,
                                 LPOVERLAPPED overlap)
{
    if (count)
        *count = 0;
    if (overlap)
        return ra2::serial::write(key, buffer, size, count, overlap);
    if (!count || (!buffer && size))
        return error(ERROR_INVALID_PARAMETER);
    auto file = lookup<FileHandle>(key);
    if (!file)
        return FALSE;
    if (!access_allowed(file, FILE_SHARE_WRITE))
        return error(ERROR_ACCESS_DENIED);
    while (*count < size) {
        auto n = write(file->descriptor(), static_cast<const char *>(buffer) + *count,
                       std::min<DWORD>(size - *count, INT_MAX));
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0)
            return error(n < 0 ? system_error() : ERROR_DISK_FULL);
        *count += static_cast<DWORD>(n);
    }
    return TRUE;
}

extern "C" DWORD WINAPI SetFilePointer(HANDLE key, LONG low, LPLONG high, DWORD origin)
{
    auto file = lookup<FileHandle>(key);
    if (!file)
        return INVALID_SET_FILE_POINTER;
    if (origin > FILE_END) {
        error(ERROR_INVALID_PARAMETER);
        return INVALID_SET_FILE_POINTER;
    }
    off_t distance = high ? std::int64_t(*high) * 0x100000000LL + static_cast<DWORD>(low) : low;
    int fd = file->descriptor();
    auto before = lseek(fd, 0, SEEK_CUR);
    auto after = lseek(fd, distance, static_cast<int>(origin));
    if (after < 0) {
        error(errno == EINVAL && distance < 0 ? ERROR_NEGATIVE_SEEK : system_error());
        return INVALID_SET_FILE_POINTER;
    }
    if (!high && after > UINT32_MAX) {
        lseek(fd, before, SEEK_SET);
        error(ERROR_INVALID_PARAMETER);
        return INVALID_SET_FILE_POINTER;
    }
    if (high)
        *high = static_cast<LONG>(after >> 32);
    SetLastError(ERROR_SUCCESS);
    return static_cast<DWORD>(after);
}

extern "C" BOOL WINAPI GetFileInformationByHandle(HANDLE key, BY_HANDLE_FILE_INFORMATION *info)
{
    if (!info)
        return error(ERROR_INVALID_PARAMETER);
    auto file = lookup<FileHandle>(key);
    if (!file)
        return FALSE;
    struct stat st;
    if (fstat(file->descriptor(), &st))
        return error(system_error());
    attributes(*info, st);
    info->dwVolumeSerialNumber = static_cast<DWORD>(st.st_dev);
    info->nNumberOfLinks = static_cast<DWORD>(st.st_nlink);
    info->nFileIndexHigh = static_cast<DWORD>(st.st_ino >> 32);
    info->nFileIndexLow = static_cast<DWORD>(st.st_ino);
    return TRUE;
}

extern "C" DWORD WINAPI GetFileSize(HANDLE key, LPDWORD high)
{
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(key, &info))
        return INVALID_FILE_SIZE;
    if (high)
        *high = info.nFileSizeHigh;
    SetLastError(ERROR_SUCCESS);
    return info.nFileSizeLow;
}

extern "C" BOOL WINAPI GetFileTime(HANDLE key, LPFILETIME created, LPFILETIME accessed,
                                   LPFILETIME modified)
{
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(key, &info))
        return FALSE;
    if (created)
        *created = info.ftCreationTime;
    if (accessed)
        *accessed = info.ftLastAccessTime;
    if (modified)
        *modified = info.ftLastWriteTime;
    return TRUE;
}

extern "C" BOOL WINAPI SetFileTime(HANDLE key, const FILETIME *created, const FILETIME *accessed,
                                   const FILETIME *modified)
{
    auto file = lookup<FileHandle>(key);
    if (!file)
        return FALSE;
    if (!access_allowed(file, FILE_SHARE_WRITE))
        return error(ERROR_ACCESS_DENIED);
    if (unix_time(created).tv_nsec != UTIME_OMIT) {
        FILETIME original;
        if (!GetFileTime(key, &original, nullptr, nullptr))
            return FALSE;
        // Linux cannot assign a new birth time. The game passes back the
        // unchanged value it read from GetFileInformationByHandle.
        if (created->dwLowDateTime != original.dwLowDateTime ||
            created->dwHighDateTime != original.dwHighDateTime)
            return error(ERROR_NOT_SUPPORTED);
    }
    timespec times[]{unix_time(accessed), unix_time(modified)};
    return futimens(file->descriptor(), times) == 0 || error(system_error());
}

extern "C" BOOL WINAPI DeleteFileA(LPCSTR name)
{
    if (ra2::files::optical_path(name)) return error(ERROR_WRITE_PROTECT);
    const std::lock_guard<std::mutex> lock(open_lock);
    ra2::files::Path path;
    struct stat st;
    if (!ra2::files::ensure_root() || !path.resolve(name, false) ||
        fstatat(path.parent, path.leaf.c_str(), &st, AT_SYMLINK_NOFOLLOW))
        return error(system_error());
    // unlinkat checks the parent directory, not the file's read-only attribute.
    // Use the same write bits as attributes() when reporting FILE_ATTRIBUTE_READONLY.
    if (!S_ISREG(st.st_mode) || !(st.st_mode & 0222))
        return error(ERROR_ACCESS_DENIED);
    if (!share_allowed(st, FILE_SHARE_DELETE,
                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE))
        return error(ERROR_SHARING_VIOLATION);
    return unlinkat(path.parent, path.leaf.c_str(), 0) == 0 || error(system_error());
}

extern "C" BOOL WINAPI CopyFileA(LPCSTR from, LPCSTR to, BOOL exclusive)
{
    auto src = CreateFileA(from, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (src == INVALID_HANDLE_VALUE)
        return FALSE;
    auto dst = CreateFileA(to, GENERIC_WRITE, 0, nullptr, exclusive ? CREATE_NEW : CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    bool copied = dst != INVALID_HANDLE_VALUE;
    if (copied) {
        std::array<char, 32768> data;
        DWORD count, written;
        do {
            copied = ReadFile(src, data.data(), data.size(), &count, nullptr) &&
                     WriteFile(dst, data.data(), count, &written, nullptr) && count == written;
        } while (copied && count);
        FILETIME modified;
        if (copied && GetFileTime(src, nullptr, nullptr, &modified))
            copied = SetFileTime(dst, nullptr, nullptr, &modified);
        CloseHandle(dst);
    }
    CloseHandle(src);
    return copied;
}
