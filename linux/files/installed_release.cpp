// SPDX-License-Identifier: GPL-3.0-or-later
#include "installed_release.h"
#include "file_path.h"
#include <array>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#ifdef __APPLE__
#include <CommonCrypto/CommonDigest.h>
#else
#include <spawn.h>
#endif
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace ra2::files {
namespace {
// Steam release of 1.001, listed in docs/MANIFEST.md. The EXE is opened as
// read-only data and never loaded into memory as code or launched.
constexpr unsigned version_1001 = (1u << 16) | 1u;
constexpr auto expected_size = 5286208;
constexpr char expected_sha256[] =
    "3e81a61775d2745d1dabe397325ef663cd994ffc194da4e998e3bf5d2d308600";
constexpr const char* media[] = {
    "GAMEMD.EXE", "RA2.MIX", "RA2MD.MIX", "LANGUAGE.MIX", "LANGMD.MIX",
    "MULTIMD.MIX", "MAPSMD03.MIX", "MOVMD03.MIX", "THEMEMD.MIX"
};

struct File {
    int fd;
    ~File() { if (fd >= 0) close(fd); }
};

bool matches_executable(int fd)
{
#ifdef __APPLE__
    // Use the system library on the already-open descriptor. macOS does
    // not ship GNU sha256sum, and the installation can be renamed mid-read.
    CC_SHA256_CTX context;
    if (!CC_SHA256_Init(&context)) return false;
    unsigned char bytes[16384];
    for (;;) {
        auto n = read(fd, bytes, sizeof(bytes));
        if (n < 0 && errno == EINTR) continue;
        if (n == 0) break;
        if (n < 0 || !CC_SHA256_Update(&context, bytes, static_cast<CC_LONG>(n))) return false;
    }
    unsigned char digest[CC_SHA256_DIGEST_LENGTH];
    if (!CC_SHA256_Final(digest, &context)) return false;
    constexpr char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < sizeof(digest); ++i)
        if (expected_sha256[2*i] != hex[digest[i] >> 4] ||
            expected_sha256[2*i+1] != hex[digest[i] & 15]) return false;
    return true;
#else
    // Use coreutils on a descriptor. Never pass a path from game data to
    // the shell and never inherit the game's shared library search path.
    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC)) return false;
    File read_end{pipefd[0]}, write_end{pipefd[1]};
    posix_spawn_file_actions_t actions;
    if (posix_spawn_file_actions_init(&actions)) return false;
    int rc = posix_spawn_file_actions_adddup2(&actions,fd,STDIN_FILENO);
    if (!rc) rc = posix_spawn_file_actions_adddup2(&actions,write_end.fd,STDOUT_FILENO);
    if (!rc) rc = posix_spawn_file_actions_addclosefrom_np(&actions,3);
    char program[] = "/usr/bin/sha256sum", locale[] = "LC_ALL=C";
    char* args[] = {program,nullptr};
    char* env[] = {locale,nullptr};
    pid_t child;
    if (!rc) rc = posix_spawn(&child,program,&actions,nullptr,args,env);
    posix_spawn_file_actions_destroy(&actions);
    if (rc) return false;
    close(write_end.fd);
    write_end.fd = -1;
    char output[80]{};
    size_t n = 0;
    while (n < sizeof(output)) {
        const auto bytes = read(read_end.fd,output+n,sizeof(output)-n);
        if (bytes < 0 && errno == EINTR) continue;
        if (bytes <= 0) break;
        n += bytes;
    }
    int status;
    pid_t done;
    do { done = waitpid(child,&status,0); } while (done < 0 && errno == EINTR);
    return done == child && WIFEXITED(status) && WEXITSTATUS(status) == 0 &&
        n == 68 && !memcmp(output,expected_sha256,64) && !memcmp(output+64,"  -\n",4);
#endif
}

struct Entry {
    struct stat info{};
    bool same(const struct stat& current) const {
        return current.st_dev == info.st_dev && current.st_ino == info.st_ino &&
               current.st_size == info.st_size &&
#ifdef __APPLE__
               current.st_ctimespec.tv_sec == info.st_ctimespec.tv_sec &&
               current.st_ctimespec.tv_nsec == info.st_ctimespec.tv_nsec;
#else
               current.st_ctim.tv_sec == info.st_ctim.tv_sec &&
               current.st_ctim.tv_nsec == info.st_ctim.tv_nsec;
#endif
    }
};

std::array<Entry,std::size(media)> checked;
bool active = false;

bool verify(bool first)
{
    for (size_t i=0; i<checked.size(); ++i) {
        Path path;
        if (!path.resolve(media[i],false)) return false;
        File file{openat(path.parent,path.leaf.c_str(),O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK)};
        struct stat current;
        if (file.fd < 0 || fstat(file.fd,&current) || !S_ISREG(current.st_mode) || current.st_size <= 0)
            return false;
        if (first) {
            checked[i].info = current;
            if (i == 0 && (current.st_size != expected_size || !matches_executable(file.fd) ||
                           fstat(file.fd,&current) || !checked[i].same(current))) return false;
        } else if (!checked[i].same(current)) return false;
    }
    return true;
}
}

InstalledRelease::InstalledRelease()
{
    if (!active && verify(true)) active = selected = true;
}

InstalledRelease::~InstalledRelease()
{
    if (selected) active = false;
}

bool steam_version(unsigned& version)
{
    if (!active) return false;
    version = verify(false) ? version_1001 : 0;
    return true;
}
}
