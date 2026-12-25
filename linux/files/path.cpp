// SPDX-License-Identifier: GPL-3.0-or-later
#include "file_path.h"
#include "descriptors.h"
#include "name_match.h"
#include "optical.h"
#include "ra2_files.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <system_error>
#include <sys/file.h>
#include <sys/mman.h>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>

namespace ra2::files
{
namespace
{

bool fail(int error)
{
    errno = error;
    return false;
}

bool lookup(int parent, std::string &name, bool create)
{
    struct stat info;
    if (fstatat(parent, name.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0)
        return true;
    if (errno != ENOENT)
        return false;

    int fd = openat(parent, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0)
        return false;
    DIR *dir = fdopendir(fd);
    if (!dir) {
        int error = errno;
        close(fd);
        return fail(error);
    }
    std::string found;
    errno = 0;
    while (dirent *entry = readdir(dir)) {
        if (equal_name(name, entry->d_name)) {
            if (!found.empty()) {
                closedir(dir);
                return fail(EEXIST); // No unique match; never overwrite an arbitrary file.
            }
            found = entry->d_name;
        }
    }
    int error = errno;
    closedir(dir);
    if (error)
        return fail(error);
    if (!found.empty())
        name = found;
    else if (!create)
        return fail(ENOENT);
    return true;
}

struct Root {
    std::mutex guard;
    std::string name;
    int fd = -1;
    int saves = -1;
    int settings = -1;

    ~Root()
    {
        if (fd >= 0) close(fd);
        if (saves >= 0) close(saves);
        if (settings >= 0) close(settings);
    }

    bool select(const char *name_arg)
    {
        std::unique_ptr<char, decltype(&free)> full(realpath(name_arg, nullptr), free);
        if (!full)
            return false;
        int next = open(full.get(), dir_flags);
        if (next < 0)
            return false;
        if (fchdir(next) != 0) {
            int error = errno;
            close(next);
            return fail(error);
        }
        if (fd >= 0)
            close(fd);
        name = full.get();
        fd = next;
        return true;
    }
};

Root &root()
{
    static Root value;
    return value;
}

bool strip_root(std::string &path, const std::string &base)
{
    if (base == "/") {
        path.erase(0, 1);
        return true;
    }
    if (path == base) {
        path = ".";
        return true;
    }
    if (path.compare(0, base.size(), base) || path.size() <= base.size() ||
        path[base.size()] != '/')
        return fail(EACCES);
    path.erase(0, base.size() + 1);
    return true;
}

// Called after resolving the drive, process cwd and absolute game prefix.
// Ignore only the components that resolve_parts skips, never a real subfolder.
bool in_root(std::string_view path)
{
    for (;;) {
        auto slash = path.find('/');
        if (slash == path.npos) return true;
        if (slash && path.substr(0, slash) != ".") return false;
        path.remove_prefix(slash + 1);
    }
}

int start_directory(std::string &path, bool redirect, bool create, Path *extra_saves)
{
    auto &base = root();
    std::lock_guard<std::mutex> lock(base.guard);
    if (base.fd < 0) {
        if (path.find(':') != std::string::npos) {
            errno = EINVAL;
            return -1;
        }
        return open(path.front() == '/' ? "/" : ".", dir_flags);
    }

    if (optical_path(path.c_str())) {
        if (path.find(':', 2) != std::string::npos) {
            errno = EINVAL;
            return -1;
        }
        const int fd = open_optical(path[0]);
        path.erase(0, 3);
        return fd;
    }
    if (path.size() >= 3 && (path[0] == 'C' || path[0] == 'c') && path[1] == ':' && path[2] == '/')
        path.erase(0, 3);
    else if (path.front() == '/') {
        if (!strip_root(path, base.name))
            return -1;
    } else {
        // SetCurrentDirectoryA may have selected a subdirectory. Reopen it
        // from the saved root descriptor, even if the process cwd changes.
        std::unique_ptr<char, decltype(&free)> cwd(getcwd(nullptr, 0), free);
        if (!cwd)
            return -1;
        std::string prefix(cwd.get());
        if (!strip_root(prefix, base.name))
            return -1;
        if (prefix != ".")
            path = prefix + "/" + path;
    }
    if (path.find(':') != std::string::npos) {
        errno = EINVAL;
        return -1;
    }
    if (redirect && base.settings >= 0 && in_root(path)) {
        const auto name = std::string_view(path).substr(path.find_last_of('/') + 1);
        if (equal_name(name, "RA2MD.INI") || equal_name(name, "KEYBOARDMD.INI")) {
            const char *readonly = std::getenv("RA2_CONFIG_READONLY");
            if (create && readonly && std::string_view(readonly) == "1") {
                errno = EROFS;
                return -1;
            }
            return fcntl(base.settings, F_DUPFD_CLOEXEC, 0);
        }
    }
    if (redirect && base.saves >= 0 && in_root(path)) {
        if (is_save_name(path))
            return fcntl(base.saves, F_DUPFD_CLOEXEC, 0);
        // A plain *.mix, for example, need not touch the save directory.
        const auto wild = path.find_last_of("*?");
        if (extra_saves && wild != path.npos) {
            const auto tail = std::string_view(path).substr(wild + 1);
            constexpr std::string_view ext = ".sav";
            if (tail.size() < ext.size() && equal_name(tail, ext.substr(ext.size() - tail.size()))) {
                extra_saves->parent = fcntl(base.saves, F_DUPFD_CLOEXEC, 0);
                if (extra_saves->parent < 0) return -1;
            }
        }
    }
    return fcntl(base.fd, F_DUPFD_CLOEXEC, 0);
}
} // namespace

bool is_save_name(std::string_view leaf)
{
    return leaf.size() >= 4 && equal_name(leaf.substr(leaf.size() - 4), ".sav");
}

bool set_user_directory(const char *directory, bool config)
{
    int next = -1;
    if (directory) {
        if (directory[0] != '/' || directory[1] == '/') return fail(EINVAL);
        Path target;
        std::string path(directory);
        target.parent = open("/", dir_flags);
        if (!target.resolve_parts(path, false, true)) return false;
        next = openat(target.parent, target.leaf.c_str(), dir_flags);
        if (next < 0) return false;
        if (!ensure_root()) {
            const int error = errno;
            close(next);
            return fail(error);
        }
    }
    auto &base = root();
    std::lock_guard<std::mutex> lock(base.guard);
    auto &target = config ? base.settings : base.saves;
    if (target >= 0) close(target);
    target = next;
    return true;
}

bool set_save_directory(const char *directory)
{
    return set_user_directory(directory, false);
}

bool set_config_directory(const char *directory)
{
    return set_user_directory(directory, true);
}

bool set_root(const char *path)
{
    if (!path || !*path)
        return fail(EINVAL);
    auto &base = root();
    std::lock_guard<std::mutex> lock(base.guard);
    return base.select(path);
}

bool ensure_root()
{
    auto &base = root();
    std::lock_guard<std::mutex> lock(base.guard);
    return base.fd >= 0 || base.select(".");
}

std::string game_root()
{
    auto &base = root();
    std::lock_guard<std::mutex> lock(base.guard);
    return base.name;
}

Path::~Path()
{
    int error = errno;
    if (parent >= 0)
        close(parent);
    errno = error;
}

// Open each directory component before looking up the next. Refuse symlinks,
// '..', network paths and drives other than C: and read-only discs.
bool Path::resolve(const char *input, bool create, bool directory)
{
    return resolve_game(input, create, directory ? Use::directory : Use::file);
}

bool Path::resolve_search(const char *pattern, Path &extra_saves)
{
    return resolve_game(pattern, true, Use::file, &extra_saves);
}

bool Path::resolve_inspection(const char *input)
{
    if (input && input[0] == '/') return resolve_external_readonly(input);
    return resolve_game(input, false, Use::inspection);
}

bool Path::resolve_game(const char *input, bool create, Use use, Path *extra_saves)
{
    const bool directory = use == Use::directory;
    if (!input || !*input)
        return fail(ENOENT);
    std::string path(input);
    if (path.front() == '\\')
        return fail(EINVAL);
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path.compare(0, 2, "//") == 0 || (!directory && path.back() == '/'))
        return fail(EINVAL);

    parent = start_directory(path, use == Use::file, create, extra_saves);
    return resolve_parts(path, create, directory);
}

bool Path::resolve_external_readonly(const char *input)
{
    if (!input || input[0] != '/' || !input[1] || input[1] == '/')
        return fail(EINVAL);
    std::string path(input);
    if (path.back() == '/') return fail(EINVAL);
    parent = open("/", dir_flags);
    return resolve_parts(path, false, false);
}

std::string selected_spelling(const std::string& name)
{
    struct stat info;
    if (name.empty() || name.find('\0') != std::string::npos ||
        lstat(name.c_str(), &info) == 0 || errno != ENOENT) return name;
    // File pickers may select files outside the engine's installation.
    // Do not canonicalize symlinks or expand '..' during a case retry.
    Path path;
    const bool absolute = name.front() == '/';
    path.parent = open(absolute ? "/" : ".", dir_flags);
    std::string input = name, spelling = absolute ? "/" : "";
    if (!path.resolve_parts(input, false, true, &spelling) ||
        fstatat(path.parent, path.leaf.c_str(), &info, AT_SYMLINK_NOFOLLOW) != 0 ||
        (!S_ISDIR(info.st_mode) && (!S_ISREG(info.st_mode) || name.back() == '/'))) return name;
    return spelling + path.leaf;
}

bool Path::resolve_parts(std::string &path, bool create, bool directory, std::string* spelling)
{
    if (parent < 0)
        return false;
    while (directory && !path.empty() && path.back() == '/')
        path.pop_back();
    if (path.empty())
        path = ".";
    std::size_t begin = 0;
    for (;;) {
        const auto end = path.find('/', begin);
        leaf = path.substr(begin, end - begin);
        if (leaf == "..")
            return fail(EACCES);
        if (end == std::string::npos) {
            if (leaf == ".")
                return directory || fail(EISDIR);
            return lookup(parent, leaf, create);
        }
        begin = end + 1;
        if (leaf.empty() || leaf == ".")
            continue;
        if (!lookup(parent, leaf, false))
            return false;
        if (spelling) *spelling += leaf + '/';
        int next = openat(parent, leaf.c_str(), dir_flags);
        if (next < 0)
            return false;
        close(parent);
        parent = next;
    }
}

// RawFileClass readers can coexist. Writers and deletion need exclusive
// access. flock follows the open file description (including duplicated
// handles) and is released by the last close, even after a fork.
static bool share_file(int fd, int operation)
{
    while (flock(fd, operation | LOCK_NB) != 0) {
        if (errno != EINTR) return false;
    }
    return true;
}

// A delete can finish between openat() and the lock. Do not truncate or
// unlink a different file if that directory entry has since been replaced.
static bool same_file(const Path& path, const struct stat& opened)
{
    struct stat current;
    if (fstatat(path.parent, path.leaf.c_str(), &current, AT_SYMLINK_NOFOLLOW) != 0)
        return false;
    return (current.st_dev == opened.st_dev && current.st_ino == opened.st_ino) || fail(ESTALE);
}

#ifdef __APPLE__
// Darwin has neither memfd_create nor /proc/self/fd. Unlink immediately
// after opening any required descriptors, before writing a single byte.
static int temporary_file(int *reader)
{
    const char *dir = std::getenv("TMPDIR");
    char path[PATH_MAX];
    int n = std::snprintf(path, sizeof(path), "%s/ra2-XXXXXX", dir && *dir ? dir : "/tmp");
    if (n < 0 || static_cast<size_t>(n) >= sizeof(path)) {
        errno = ENAMETOOLONG;
        return -1;
    }
    int fd = mkostemp(path, O_CLOEXEC);
    if (fd < 0) return -1;
    int error = 0;
    if (reader) {
        *reader = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        struct stat writable{}, readonly{};
        if (*reader < 0 || fstat(fd, &writable) || fstat(*reader, &readonly))
            error = errno;
        else if (writable.st_dev != readonly.st_dev || writable.st_ino != readonly.st_ino)
            error = ESTALE;
    }
    if (unlink(path) < 0) error = errno;
    if (!error) return fd;
    if (reader && *reader >= 0) close(*reader);
    close(fd);
    errno = error;
    return -1;
}

static int reopen_readonly(int source)
{
    // Keep an independent file position. Reopen only if the path still
    // designates the original file, including after a rename.
    char path[PATH_MAX];
    struct stat original{}, current{};
    if (fstat(source, &original) < 0) return -1;
    if (original.st_nlink && fcntl(source, F_GETPATH, path) == 0) {
        int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        if (fd >= 0) {
            if (!fstat(fd, &current) && original.st_dev == current.st_dev &&
                original.st_ino == current.st_ino) return fd;
            close(fd);
        }
    }
    // Anonymous map packets and selected files unlinked after opening
    // have no path. Copy from the still-open descriptor, not a replacement.
    int reader;
    int fd = temporary_file(&reader);
    if (fd < 0) return -1;
    char buffer[16384];
    int error = 0;
    for (off_t offset = 0; offset < original.st_size;) {
        const auto size = std::min<off_t>(sizeof(buffer), original.st_size - offset);
        auto count = pread(source, buffer, size, offset);
        if (count < 0 && errno == EINTR) continue;
        auto written = count > 0 ? write(fd, buffer, count) : count;
        if (written < 0 && errno == EINTR) continue;
        if (written <= 0) {
            error = written < 0 ? errno : EIO;
            break;
        }
        offset += written;
    }
    close(fd);
    if (!error) return reader;
    close(reader);
    errno = error;
    return -1;
}
#endif

int anonymous_file(const char *name)
{
#ifdef __APPLE__
    (void)name;
    return temporary_file(nullptr);
#else
    return memfd_create(name, MFD_CLOEXEC);
#endif
}

thread_local FileAlias* FileAlias::current = nullptr;

FileAlias::FileAlias(const void* bytes, std::size_t size)
{
    fd = anonymous_file("ra2-map");
    if (fd < 0) throw std::system_error(errno, std::generic_category(), "Creating a map buffer");
    auto data = static_cast<const char*>(bytes);
    while (size) {
        const auto n = ::write(fd, data, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            const int error = n < 0 ? errno : EIO;
            close(fd);
            throw std::system_error(error, std::generic_category(), "Buffering the selected map");
        }
        data += n;
        size -= n;
    }
    // A colon is not legal in game paths. Ordinary filesystem requests
    // cannot alias this name once the buffer goes out of scope.
    std::snprintf(label, sizeof(label), ":memory:%d", fd);
    previous = current;
    current = this;
}

FileAlias::FileAlias(const char* absolute)
{
    Path path;
    if (!path.resolve_external_readonly(absolute))
        throw std::system_error(errno, std::generic_category(), "Finding the selected file");
    fd = openat(path.parent, path.leaf.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) throw std::system_error(errno, std::generic_category(), "Opening the selected file");
    struct stat status{};
    int error = 0;
    if (fstat(fd, &status) < 0) error = errno;
    else if (!S_ISREG(status.st_mode)) error = EINVAL;
    else if (status.st_size > INT_MAX) error = EFBIG;
    else if (!share_file(fd, LOCK_SH)) error = errno;
    // Preserve the basename for the engine's subtitle lookup. Deep parent
    // paths do not count against the engine's fixed-size filename fields.
    else if (std::snprintf(label, sizeof(label), ":selected:%d/%s", fd, path.leaf.c_str()) >= int(sizeof(label)))
        error = ENAMETOOLONG;
    if (error) {
        close(fd);
        throw std::system_error(error, std::generic_category(), "Reading the selected file");
    }
    previous = current;
    current = this;
}

FileAlias::~FileAlias()
{
    auto link = &current;
    while (*link && *link != this) link = &(*link)->previous;
    if (*link) *link = previous;
    close(fd);
}

int open_file(const char *name, int rights, bool subfile)
{
    const bool write = rights & FileClass::WRITE;
    if (name && *name == ':') {
        for (auto* file = FileAlias::current; file; file = file->previous) {
            if (std::string_view(name) != file->label) continue;
            if (write) {
                errno = EROFS;
                return -1;
            }
            // dup() would share the seek position with the other readers.
#ifdef __APPLE__
            int fd = reopen_readonly(file->fd);
#else
            char path[48]{};
            std::snprintf(path, sizeof(path), "/proc/self/fd/%d", file->fd);
            int fd = open(path, O_RDONLY | O_CLOEXEC);
#endif
            if (fd >= 0 && !share_file(fd, LOCK_SH)) {
                const int error = errno;
                close(fd);
                errno = error;
                return -1;
            }
            return fd;
        }
    }
    if (write && optical_path(name)) {
        errno = EROFS;
        return -1;
    }
    Path path;
    if ((write && !ensure_root()) || !path.resolve(name, write && !subfile))
        return -1;

    // Never truncate a device, directory or oversized file. O_NONBLOCK avoids
    // waiting for a writer if a FIFO is substituted during the lookup.
    int flags = O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK;
    flags |= write ? (rights & FileClass::READ ? O_RDWR : O_WRONLY) : O_RDONLY;
    if (write && !subfile)
        flags |= O_CREAT;
    int fd = openat(path.parent, path.leaf.c_str(), flags, 0666);
    if (fd < 0)
        return -1;
    struct stat status;
    int error = 0;
    if (fstat(fd, &status) < 0)
        error = errno;
    else if (!S_ISREG(status.st_mode))
        error = EINVAL;
    else if (write && (status.st_nlink != 1 || !(status.st_mode & 0222)))
        error = EACCES;
    else if (status.st_size > INT_MAX)
        error = EFBIG;
    else if (!share_file(fd, write ? LOCK_EX : LOCK_SH) || !same_file(path, status))
        error = errno;
    else if (!subfile && rights == FileClass::WRITE && ftruncate(fd, 0) < 0)
        error = errno;
    if (error) {
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

bool remove_file(const char *name)
{
    if (optical_path(name)) return fail(EROFS);
    Path path;
    if (!ensure_root() || !path.resolve(name, false))
        return false;
    struct stat status;
    if (fstatat(path.parent, path.leaf.c_str(), &status, AT_SYMLINK_NOFOLLOW) != 0)
        return false;
    if (!S_ISREG(status.st_mode))
        return fail(EINVAL);
    if (!(status.st_mode & 0222))
        return fail(EACCES);
    const int fd = openat(path.parent, path.leaf.c_str(), O_WRONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat opened;
    int error = 0;
    if (fstat(fd, &opened) != 0 || !share_file(fd, LOCK_EX) || !same_file(path, opened))
        error = errno;
    else if (opened.st_dev != status.st_dev || opened.st_ino != status.st_ino)
        error = ESTALE;
    else if (unlinkat(path.parent, path.leaf.c_str(), 0) != 0)
        error = errno;
    close(fd);
    return !error || fail(error);
}
} // namespace ra2::files
