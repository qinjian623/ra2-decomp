// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <unistd.h>
#include <sys/stat.h>
#ifndef O_BINARY
#define O_BINARY 0
#endif
inline long filelength(int fd) {
    struct stat s{};
    return fstat(fd,&s) == 0 ? s.st_size : -1;
}
