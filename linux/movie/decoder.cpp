// SPDX-License-Identifier: GPL-3.0-or-later
#include "decoder.h"
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>
#ifdef __APPLE__
#include <crt_externs.h>
#include <mach-o/dyld.h>
#include <limits.h>
#endif

namespace ra2::movie {
namespace {
// run.sh and the engine may enter a directory containing third-party game
// data. Never resolve a program relative to that directory.
std::string ffmpeg()
{
    if (auto* path = std::getenv("RA2_FFMPEG"); path && *path)
        return *path == '/' ? path : "";
#ifdef __APPLE__
    char executable[PATH_MAX];
    uint32_t size = sizeof(executable);
    if (_NSGetExecutablePath(executable, &size) == 0 && executable[0] == '/') {
        std::string sibling(executable);
        sibling.replace(sibling.rfind('/') + 1, std::string::npos, "ffmpeg");
        if (::access(sibling.c_str(), X_OK) == 0) return sibling;
    }
#endif
    if (auto* path = std::getenv("PATH")) {
        std::string_view dirs(path);
        while (!dirs.empty()) {
            const auto sep = dirs.find(':');
            if (dirs.front() == '/') {
                auto file = std::string(dirs.substr(0, sep)) + "/ffmpeg";
                struct stat info{};
                if (::stat(file.c_str(), &info) == 0 && S_ISREG(info.st_mode) &&
                    ::access(file.c_str(), X_OK) == 0) return file;
            }
            if (sep == dirs.npos) break;
            dirs.remove_prefix(sep + 1);
        }
    }
#ifdef RA2_FFMPEG
    // Preserve an absolute executable explicitly selected with CMake.
    if (RA2_FFMPEG[0] == '/') return RA2_FFMPEG;
#endif
    return {};
}
} // namespace

bool Decoder::start(int file, std::int64_t begin, std::int64_t length, bool audio, double seconds)
{
    close();
    auto program = ffmpeg();
    if (program.empty()) {
        errno = ENOENT;
        return false;
    }
    // FFmpeg reads only the opened file descriptor. No asset name or shell command is passed.
#ifdef __APPLE__
    constexpr auto fd_path = ",,:/dev/fd/3";
#else
    constexpr auto fd_path = ",,:/proc/self/fd/3";
#endif
    std::string input = "subfile,,start," + std::to_string(begin) + ",end," +
                        std::to_string(begin + length) + fd_path;
    std::vector<std::string> opts{program, "-nostdin", "-loglevel", "error", "-xerror",
        "-protocol_whitelist", "subfile,file,pipe", "-threads", "1", "-filter_threads", "1", "-f", "bink", "-i", input};
    if (seconds > 0) opts.insert(opts.end(), {"-ss", std::to_string(seconds)});
    if (audio)
        opts.insert(opts.end(), {"-map", "0:a:0", "-vn", "-ac", "2", "-ar", "44100", "-f", "s16le"});
    else
        opts.insert(opts.end(), {"-map", "0:v:0", "-an", "-pix_fmt", "rgb565le",
                                 "-threads:v", "1", "-c:v", "rawvideo", "-f", "rawvideo"});
    opts.emplace_back("pipe:1");
    std::vector<char*> args;
    for (auto& arg : opts) args.push_back(arg.data());
    args.push_back(nullptr);

    int pipe[2];
#ifdef __APPLE__
    if (::pipe(pipe)) return false;
    if (fcntl(pipe[0], F_SETFD, FD_CLOEXEC) || fcntl(pipe[1], F_SETFD, FD_CLOEXEC)) {
        ::close(pipe[0]);
        ::close(pipe[1]);
        return false;
    }
#else
    if (::pipe2(pipe, O_CLOEXEC)) return false;
#endif
    const int flags = fcntl(pipe[0], F_GETFL);
    if (flags < 0 || fcntl(pipe[0], F_SETFL, flags | O_NONBLOCK)) {
        ::close(pipe[0]);
        ::close(pipe[1]);
        return false;
    }
    // file is a duplicate numbered >= 4. Copy the output first in case
    // its descriptor happens to be 3.
    posix_spawn_file_actions_t actions;
    int rc = posix_spawn_file_actions_init(&actions);
    if (!rc) {
        rc = posix_spawn_file_actions_adddup2(&actions, pipe[1], STDOUT_FILENO);
#ifdef __APPLE__
        // /dev/fd duplicates a shared seek position on Darwin. Give audio,
        // video and the MIX reader independent cursors on the same file.
        char path[PATH_MAX];
        struct stat original{}, reopened{};
        int input_fd = -1;
        if (!rc && (::fstat(file, &original) || fcntl(file, F_GETPATH, path) ||
                    (input_fd = ::open(path, O_RDONLY | O_CLOEXEC)) < 0 ||
                    ::fstat(input_fd, &reopened))) rc = errno;
        if (!rc && (original.st_dev != reopened.st_dev || original.st_ino != reopened.st_ino)) rc = ESTALE;
        if (!rc) rc = posix_spawn_file_actions_adddup2(&actions, input_fd, 3);
        posix_spawnattr_t attr;
        if (!rc && !(rc = posix_spawnattr_init(&attr))) {
            rc = posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
            if (!rc) rc = posix_spawn_file_actions_addinherit_np(&actions, STDERR_FILENO);
            if (!rc) rc = posix_spawn(&pid, args[0], &actions, &attr, args.data(), *_NSGetEnviron());
            posix_spawnattr_destroy(&attr);
        }
        if (input_fd >= 0) ::close(input_fd);
#else
        if (!rc) rc = posix_spawn_file_actions_adddup2(&actions, file, 3);
#ifdef __GLIBC__
#if __GLIBC_PREREQ(2, 34)
        if (!rc) rc = posix_spawn_file_actions_addclosefrom_np(&actions, 4);
#endif
#endif
        if (!rc) rc = posix_spawn(&pid, args[0], &actions, nullptr, args.data(), environ);
#endif
        posix_spawn_file_actions_destroy(&actions);
    }
    ::close(pipe[1]);
    if (rc) {
        ::close(pipe[0]);
        pid = -1;
        errno = rc;
        return false;
    }
    output = pipe[0];
    return true;
}

void Decoder::close()
{
    // On a menu change, stop the producer before closing its pipe. An
    // intentional cancellation must not turn into an FFmpeg write error.
    if (pid > 0) {
        int status;
        pid_t done;
        do { done = waitpid(pid, &status, WNOHANG); } while (done < 0 && errno == EINTR);
        if (!done) {
            // An abandoned decoder may be blocked on a full pipe.
            kill(pid, SIGKILL);
            while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
        }
        pid = -1;
    }
    if (output >= 0) ::close(output);
    output = -1;
}

bool Decoder::read_frame(void* data, std::size_t bytes)
{
    if (!running()) return false;
    using namespace std::chrono;
    auto end = steady_clock::now() + seconds(5);
    auto pos = static_cast<std::uint8_t*>(data);
    while (bytes) {
        auto timeout = duration_cast<milliseconds>(end-steady_clock::now()).count();
        if (timeout <= 0) return false;
        pollfd p{output, POLLIN, 0};
        const int n = poll(&p, 1, int(timeout));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        const auto got = read(output, pos, bytes);
        if (got < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (got <= 0) return false;
        bytes -= got;
        pos += got;
    }
    return true;
}

int Decoder::read_samples(void* data, std::size_t capacity, int timeout_ms)
{
    if (!running()) return 0;
    if (timeout_ms > 0) {
        pollfd p{output, POLLIN, 0};
        if (poll(&p, 1, timeout_ms) <= 0) return 0;
    }
    auto n = read(output, data, capacity);
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) return 0;
    if (n <= 0) {
        close();
        return 0;
    }
    return int(n);
}
} // namespace ra2::movie
