// SPDX-License-Identifier: GPL-3.0-or-later
#include "detail.h"
#include "descriptors.h"
#include "name_match.h"
#include "optical.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#ifdef __APPLE__
#include <sys/mount.h>
#else
#include <linux/magic.h>
#include <sys/statfs.h>
#endif
#include <mutex>
#include <string>
#include <sys/statvfs.h>
#include <vector>

using namespace ra2::winfiles;

namespace
{
// DOS *.* also matches names with no extension. Brackets are literal.
// A question mark or a retry after '*' advances a whole UTF-8 character.
bool matches(std::string_view pattern, std::string_view name)
{
    using ra2::files::next_name_char;
    if (pattern == "*.*") return true;
    std::string_view wild, retry;
    while (!name.empty()) {
        if (!pattern.empty() && pattern.front() == '*') {
            pattern.remove_prefix(1);
            wild = pattern;
            retry = name;
            continue;
        }
        if (!pattern.empty()) {
            const auto ch = next_name_char(pattern);
            const auto value = next_name_char(name);
            if (ch == '?' || ch == value) continue;
        }
        if (retry.empty()) return false;
        next_name_char(retry);
        pattern = wild;
        name = retry;
    }
    return pattern.find_first_not_of('*') == std::string_view::npos;
}

struct Search final : ra2::platform::Handle {
    std::mutex guard;
    std::vector<WIN32_FIND_DATAA> matches;
    std::size_t next = 1;
};

int directory(const char *name)
{
    ra2::files::Path path;
    if (!ra2::files::ensure_root() || !path.resolve(name, false, true))
        return -1;
    return openat(path.parent, path.leaf.c_str(), ra2::files::dir_flags);
}

bool set_string(char *dest, DWORD capacity, const char *s)
{
    if (!dest)
        return true;
    auto n = std::strlen(s) + 1;
    if (n > capacity)
        return error(ERROR_MORE_DATA);
    std::memcpy(dest, s, n);
    return true;
}

const char *filesystem_type(const struct statfs &fs)
{
#ifdef __APPLE__
    if (!std::strcmp(fs.f_fstypename, "cd9660")) return "CDFS";
    if (!std::strcmp(fs.f_fstypename, "udf")) return "UDF";
    return fs.f_fstypename;
#else
    switch (static_cast<unsigned long>(fs.f_type)) {
    case ISOFS_SUPER_MAGIC:
        return "CDFS";
    case UDF_SUPER_MAGIC:
        return "UDF";
    case BTRFS_SUPER_MAGIC:
        return "BTRFS";
    case EXT4_SUPER_MAGIC:
        return "EXT";
    case XFS_SUPER_MAGIC:
        return "XFS";
    case TMPFS_MAGIC:
        return "TMPFS";
    case OVERLAYFS_SUPER_MAGIC:
        return "OVERLAYFS";
    default:
        return "Linux";
    }
#endif
}
} // namespace

extern "C" HANDLE WINAPI FindFirstFileA(LPCSTR pattern, LPWIN32_FIND_DATAA out)
{
    auto fail = [](DWORD code) {
        error(code);
        return INVALID_HANDLE_VALUE;
    };
    if (!out)
        return fail(ERROR_INVALID_PARAMETER);
    ra2::files::Path path, extra_saves;
    if (!ra2::files::ensure_root() || !path.resolve_search(pattern, extra_saves))
        return fail(system_error());

    auto search = std::make_shared<Search>();
    const bool wildcard = path.leaf.find_first_of("*?") != std::string::npos;
    for (int parent : {path.parent, extra_saves.parent}) {
        if (parent < 0) continue;
        int fd = openat(parent, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if (fd < 0)
            return fail(system_error());
        std::unique_ptr<DIR, decltype(&closedir)> dir(fdopendir(fd), closedir);
        if (!dir) {
            auto code = system_error();
            close(fd);
            return fail(code);
        }
#ifdef __APPLE__
        // A successful fstatat on case-insensitive APFS can retain the
        // caller's spelling. Return the actual name reported by readdir.
        const bool folded = !wildcard && fpathconf(fd, _PC_CASE_SENSITIVE) == 0;
#else
        const bool folded = false;
#endif
        for (;;) {
            errno = 0;
            auto *e = readdir(dir.get());
            if (!e) {
                if (errno)
                    return fail(system_error());
                break;
            }
            const char *name = e->d_name;
            if (!std::strcmp(name, ".") || !std::strcmp(name, ".."))
                continue;
            if (wildcard || folded ? !matches(path.leaf.c_str(), name) : path.leaf != name)
                continue;
            struct stat st;
            if (fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) ||
                (!S_ISREG(st.st_mode) && !S_ISDIR(st.st_mode)))
                continue;
            if (extra_saves.parent >= 0) {
                const bool save = S_ISREG(st.st_mode) && ra2::files::is_save_name(name);
                if (save != (parent == extra_saves.parent)) continue;
            }
            WIN32_FIND_DATAA item{};
            attributes(item, st);
            if (name[0] == '.')
                item.dwFileAttributes =
                    (item.dwFileAttributes & ~FILE_ATTRIBUTE_NORMAL) | FILE_ATTRIBUTE_HIDDEN;
            if (std::strlen(name) >= sizeof item.cFileName)
                continue;
            std::strcpy(item.cFileName, name);
            search->matches.push_back(item);
        }
    }
    if (search->matches.empty())
        return fail(ERROR_FILE_NOT_FOUND);
    std::sort(search->matches.begin(), search->matches.end(), [](const auto &a, const auto &b) {
        int diff = strcasecmp(a.cFileName, b.cFileName);
        return diff ? diff < 0 : std::strcmp(a.cFileName, b.cFileName) < 0;
    });
    *out = search->matches.front();
    auto key = ra2::platform::publish(search);
    return key ? key : INVALID_HANDLE_VALUE;
}

extern "C" BOOL WINAPI FindNextFileA(HANDLE key, LPWIN32_FIND_DATAA out)
{
    if (!out)
        return error(ERROR_INVALID_PARAMETER);
    auto search = ra2::platform::lookup<Search>(key);
    if (!search)
        return FALSE;
    std::lock_guard<std::mutex> lock(search->guard);
    if (search->next == search->matches.size())
        return error(ERROR_NO_MORE_FILES);
    *out = search->matches[search->next++];
    return TRUE;
}

extern "C" BOOL WINAPI FindClose(HANDLE key)
{
    return ra2::platform::lookup<Search>(key) && CloseHandle(key);
}

extern "C" BOOL WINAPI CreateDirectoryA(LPCSTR name, LPSECURITY_ATTRIBUTES)
{
    if (ra2::files::optical_path(name)) return error(ERROR_WRITE_PROTECT);
    ra2::files::Path path;
    if (!ra2::files::ensure_root() || !path.resolve(name, true, true))
        return error(system_error());
    return mkdirat(path.parent, path.leaf.c_str(), 0777) == 0 || error(system_error());
}

extern "C" BOOL WINAPI SetCurrentDirectoryA(LPCSTR name)
{
    // Keep relative saves and configuration paths anchored to C:.
    if (ra2::files::optical_path(name)) return error(ERROR_ACCESS_DENIED);
    Descriptor dir(directory(name));
    return (dir.fd >= 0 && fchdir(dir.fd) == 0) || error(system_error());
}

extern "C" UINT WINAPI GetCurrentDirectoryA(UINT capacity, LPSTR out)
{
    if (!ra2::files::ensure_root())
        return error(system_error());
    std::unique_ptr<char, decltype(&std::free)> path(getcwd(nullptr, 0), std::free);
    if (!path)
        return error(system_error());
    std::string full(path.get()), base = ra2::files::game_root();
    if (full != base && base != "/" && full.compare(0, base.size() + 1, base + "/"))
        return error(ERROR_ACCESS_DENIED);
    std::string result = "C:\\";
    if (full != base)
        result += full.substr(base == "/" ? 1 : base.size() + 1);
    std::replace(result.begin(), result.end(), '/', '\\');
    if (capacity <= result.size())
        return result.size() + 1;
    if (!out)
        return error(ERROR_INVALID_PARAMETER);
    std::memcpy(out, result.c_str(), result.size() + 1);
    return result.size();
}

extern "C" UINT WINAPI GetTempFileNameA(LPCSTR dir, LPCSTR prefix, UINT unique, LPSTR out)
{
    if (!dir || !*dir || !prefix || !out || std::strpbrk(prefix, "/\\:"))
        return error(ERROR_INVALID_PARAMETER);
    if (ra2::files::optical_path(dir)) return error(ERROR_WRITE_PROTECT);
    Descriptor parent(directory(dir));
    if (parent.fd < 0)
        return error(system_error());
    std::string start = dir;
    if (start.back() != '/' && start.back() != '\\')
        start += '\\';
    static std::atomic<unsigned> serial{1};
    for (unsigned i = 0; i < 65536; ++i) {
        UINT num = unique ? unique : serial.fetch_add(1) & 0xffff;
        if (!num)
            continue;
        char name[16];
        std::snprintf(name, sizeof name, "%.3s%04X.tmp", prefix, num & 0xffff);
        auto path = start + name;
        if (path.size() >= MAX_PATH)
            return error(ERROR_FILENAME_EXCED_RANGE);
        if (!unique) {
            Descriptor temp(openat(parent.fd, name,
                                   O_CLOEXEC | O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600));
            if (temp.fd < 0) {
                if (errno == EEXIST)
                    continue;
                return error(system_error());
            }
        }
        std::memcpy(out, path.c_str(), path.size() + 1);
        return num;
    }
    return error(ERROR_FILE_EXISTS);
}

extern "C" UINT WINAPI GetLogicalDriveStringsA(UINT capacity, LPSTR out)
{
    const UINT count = 1 + static_cast<UINT>(ra2::files::optical_count());
    if (capacity < 4 * count + 1)
        return 4 * count + 1;
    if (!out)
        return error(ERROR_INVALID_PARAMETER);
    for (UINT i = 0; i < count; ++i) {
        std::memcpy(out + 4*i, "C:\\", 4);
        out[4*i] += i;
    }
    out[4*count] = 0;
    return 4 * count;
}

extern "C" UINT WINAPI GetDriveTypeA(LPCSTR root)
{
    // A tray is still an optical drive before its first disc is mounted.
    if (ra2::files::optical_path(root) && !root[3])
        return ra2::files::optical_drive(root[0]) ? DRIVE_CDROM : DRIVE_NO_ROOT_DIR;
    Descriptor dir(directory(root ? root : "."));
    if (dir.fd < 0) return DRIVE_NO_ROOT_DIR;
    return ra2::files::optical_path(root) ? DRIVE_CDROM : DRIVE_FIXED;
}

extern "C" BOOL WINAPI GetDiskFreeSpaceA(LPCSTR root, LPDWORD sectors, LPDWORD bytes,
                                         LPDWORD free_clusters, LPDWORD total)
{
    Descriptor dir(directory(root ? root : "."));
    struct statvfs st;
    if (dir.fd < 0 || fstatvfs(dir.fd, &st))
        return error(system_error());
    auto block = st.f_frsize ? st.f_frsize : st.f_bsize;
    auto unit = block && !(block % 512) ? 512 : block;
    if (!unit)
        return error(ERROR_INVALID_DATA);
    if (sectors)
        *sectors = block / unit;
    if (bytes)
        *bytes = unit;
    if (free_clusters)
        *free_clusters = std::min<std::uint64_t>(UINT32_MAX, st.f_bavail);
    if (total)
        *total = std::min<std::uint64_t>(UINT32_MAX, st.f_blocks);
    return TRUE;
}

extern "C" BOOL WINAPI GetVolumeInformationA(LPCSTR root, LPSTR name, DWORD name_size,
                                             LPDWORD serial, LPDWORD max_component, LPDWORD flags,
                                             LPSTR filesystem, DWORD filesystem_size)
{
    Descriptor dir(directory(root ? root : "."));
    struct statfs fs;
    struct stat st;
    if (dir.fd < 0 || fstatfs(dir.fd, &fs) || fstat(dir.fd, &st))
        return error(system_error());
    const bool disc = ra2::files::optical_path(root);
    auto label = disc ? ra2::files::volume_label(dir.fd) : std::string{};
    if (!set_string(name, name_size, label.c_str()) ||
        !set_string(filesystem, filesystem_size, filesystem_type(fs)))
        return FALSE;
    if (serial)
        *serial = static_cast<DWORD>(st.st_dev);
#ifdef __APPLE__
    if (max_component) {
        long limit = fpathconf(dir.fd, _PC_NAME_MAX);
        *max_component = limit > 0 ? static_cast<DWORD>(limit) : NAME_MAX;
    }
    const bool sensitive = fpathconf(dir.fd, _PC_CASE_SENSITIVE) > 0;
#else
    if (max_component)
        *max_component = fs.f_namelen;
    const bool sensitive = true;
#endif
    if (flags)
        *flags = FILE_CASE_PRESERVED_NAMES | (sensitive ? FILE_CASE_SENSITIVE_SEARCH : 0) |
                 (disc ? FILE_READ_ONLY_VOLUME : 0);
    return TRUE;
}
