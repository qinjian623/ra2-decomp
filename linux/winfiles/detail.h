// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "file_path.h"
#include "handles.h"
#include <cerrno>
#include <cstdint>
#include <sys/stat.h>
#include <unistd.h>
#include <windows.h>

namespace ra2::winfiles
{
inline BOOL error(DWORD code)
{
    SetLastError(code);
    return FALSE;
}
DWORD system_error(int value = errno);
FILETIME file_time(timespec value);

template <class T> void attributes(T &info, const struct stat &st)
{
    bool directory = S_ISDIR(st.st_mode);
    info.dwFileAttributes = directory ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    if (!(st.st_mode & 0222))
        info.dwFileAttributes =
            FILE_ATTRIBUTE_READONLY | (directory ? FILE_ATTRIBUTE_DIRECTORY : 0);
#ifdef __APPLE__
    info.ftCreationTime = file_time(st.st_birthtimespec);
    info.ftLastAccessTime = file_time(st.st_atimespec);
    info.ftLastWriteTime = file_time(st.st_mtimespec);
#else
    // ctime is the closest portable fallback when a birth time is unavailable.
    info.ftCreationTime = file_time(st.st_ctim);
    info.ftLastAccessTime = file_time(st.st_atim);
    info.ftLastWriteTime = file_time(st.st_mtim);
#endif
    info.nFileSizeHigh = directory ? 0 : static_cast<DWORD>(st.st_size >> 32);
    info.nFileSizeLow = directory ? 0 : static_cast<DWORD>(st.st_size);
}

struct Descriptor {
    int fd;
    explicit Descriptor(int value = -1) : fd(value) {}
    Descriptor(const Descriptor &) = delete;
    Descriptor &operator=(const Descriptor &) = delete;
    ~Descriptor()
    {
        if (fd >= 0)
            close(fd);
    }
};
} // namespace ra2::winfiles
