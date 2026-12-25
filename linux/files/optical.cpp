// SPDX-License-Identifier: GPL-3.0-or-later
#include "optical.h"
#include "descriptors.h"
#include "optical_drives.h"
#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <sys/stat.h>
#ifdef __APPLE__
#include <sys/attr.h>
#include <sys/mount.h>
#else
#include <linux/magic.h>
#include <mntent.h>
#include <scsi/scsi.h>
#include <sys/sysmacros.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#endif
#include <unistd.h>
#include <vector>

namespace ra2::files {
namespace {
using detail::Drive;

#ifdef __APPLE__
constexpr unsigned TYPE_ROM = 5; // SCSI type used by the sysfs parsing test.

bool optical(const struct statfs& fs)
{
    return (fs.f_flags & MNT_RDONLY) &&
           (!std::strcmp(fs.f_fstypename, "cd9660") || !std::strcmp(fs.f_fstypename, "udf"));
}
#endif

int inspect(const char* path, dev_t& device)
{
    int fd = open(path, dir_flags);
    if (fd < 0) return -1;
    struct statfs fs{};
    struct stat st{};
#ifdef __APPLE__
    if (fstat(fd, &st) || fstatfs(fd, &fs) || !optical(fs)) {
#else
    struct statvfs flags{};
    if (fstat(fd, &st) || fstatfs(fd, &fs) || (fs.f_type != ISOFS_SUPER_MAGIC && fs.f_type != UDF_SUPER_MAGIC) ||
        fstatvfs(fd, &flags) || !(flags.f_flag & ST_RDONLY)) {
#endif
        close(fd);
        errno = ENODEV;
        return -1;
    }
    device = st.st_dev;
    return fd;
}

std::vector<Drive> mounted_discs()
{
    std::vector<Drive> discs;
#ifdef __APPLE__
    struct statfs* mounts = nullptr;
    int count = getmntinfo_r_np(&mounts, MNT_NOWAIT);
    for (int i = 0; i < count; ++i) {
        if (!optical(mounts[i])) continue;
        dev_t device;
        int fd = inspect(mounts[i].f_mntonname, device);
        if (fd < 0) continue;
        close(fd);
        discs.push_back({device, mounts[i].f_mntonname});
    }
    std::free(mounts);
#else
    std::unique_ptr<FILE, decltype(&endmntent)> mounts(setmntent("/proc/self/mounts", "re"), endmntent);
    if (!mounts) return discs;
    mntent item{};
    char line[16384];
    while (getmntent_r(mounts.get(), &item, line, sizeof line)) {
        if (std::strcmp(item.mnt_type, "iso9660") && std::strcmp(item.mnt_type, "udf")) continue;
        if (!hasmntopt(&item, "ro")) continue;
        dev_t device;
        int fd = inspect(item.mnt_dir,device);
        if (fd < 0) continue;
        close(fd);
        discs.push_back({device,item.mnt_dir});
    }
#endif
    return discs;
}

auto& drives()
{
#ifdef __APPLE__
    static auto list = detail::optical_drives(nullptr, mounted_discs());
#else
    static auto list = detail::optical_drives("/sys/class/block", mounted_discs());
#endif
    return list;
}

int check_mount(const Drive& drive)
{
    if (drive.mount.empty()) return -1;
    dev_t current;
    const int fd = inspect(drive.mount.c_str(),current);
    if (fd >= 0 && current != drive.device) {
        close(fd);
        errno = ENODEV;
        return -1;
    }
    return fd;
}

char upper(char c) { return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c; }

#ifndef __APPLE__
// udev encodes spaces and other non-filename characters as \xHH.
std::string decode_label(const char* name)
{
    std::string out;
    while (*name) {
        if (name[0] == '\\' && name[1] == 'x' && name[2] && name[3]) {
            unsigned byte = 0;
            auto result = std::from_chars(name+2, name+4, byte, 16);
            if (result.ptr == name+4 && byte) {
                out += static_cast<char>(byte);
                name += 4;
                continue;
            }
        }
        out += *name++;
    }
    return out;
}
#endif
} // namespace

std::vector<Drive> detail::optical_drives(const char* sysfs, std::vector<Drive> mounts)
{
    // GetCDClass enumerates before main. Keep a letter for each physical
    // optical drive even if the user has not inserted a disc yet.
    std::vector<Drive> result;
    auto add = [&](Drive drive) {
        if (result.size() == 23) return;
        for (auto& known : result) {
            if (known.device != drive.device) continue;
            if (known.mount.empty()) known.mount = drive.mount;
            return;
        }
        result.push_back(std::move(drive));
    };
    if (DIR* dir = sysfs ? opendir(sysfs) : nullptr) {
        while (auto* file = readdir(dir)) {
            if (file->d_name[0] == '.') continue;
            const std::string path = std::string(sysfs) + "/" + file->d_name;
            // Only optical SCSI devices report TYPE_ROM. A numbered loop
            // device is included separately if a real volume is mounted.
            auto type = std::fopen((path + "/device/type").c_str(), "re");
            if (!type) continue;
            unsigned kind;
            const bool optical = std::fscanf(type,"%u",&kind) == 1 && kind == TYPE_ROM;
            std::fclose(type);
            if (!optical) continue;
            auto dev = std::fopen((path + "/dev").c_str(), "re");
            if (!dev) continue;
            unsigned major_id, minor_id;
            if (std::fscanf(dev,"%u:%u",&major_id,&minor_id) == 2)
                add({makedev(major_id,minor_id),{}});
            std::fclose(dev);
        }
        closedir(dir);
    }
    std::sort(result.begin(),result.end(),[](const Drive& a, const Drive& b) { return a.device < b.device; });
    std::sort(mounts.begin(),mounts.end(),[](const Drive& a, const Drive& b) { return a.mount < b.mount; });
    for (auto& mount : mounts) add(std::move(mount));
    return result;
}

std::size_t optical_count() { return drives().size(); }

bool optical_drive(char drive)
{
    return static_cast<std::size_t>(upper(drive) - 'D') < optical_count();
}

bool optical_path(const char* path)
{
    return path && upper(path[0]) >= 'D' && upper(path[0]) <= 'Z' &&
           path[1] == ':' && (path[2] == '\\' || path[2] == '/');
}

int open_optical(char drive)
{
    if (optical_drive(drive)) {
        static std::mutex mutex;
        const std::lock_guard<std::mutex> lock(mutex);
        auto& slot = drives()[upper(drive) - 'D'];
        if (int fd = check_mount(slot); fd >= 0) return fd;
        // On a disc change the desktop can mount this same device under a
        // different label. Never keep the old mount open across a swap.
        for (auto& disc : mounted_discs()) {
            if (disc.device != slot.device) continue;
            if (int fd = check_mount(disc); fd >= 0) {
                slot.mount = std::move(disc.mount);
                return fd;
            }
        }
    }
    errno = ENODEV;
    return -1;
}

std::string volume_label(int fd)
{
#ifdef __APPLE__
    struct attrlist request{};
    request.bitmapcount = ATTR_BIT_MAP_COUNT;
    request.volattr = ATTR_VOL_INFO | ATTR_VOL_NAME;
    struct {
        uint32_t length;
        attrreference_t name;
        char text[PATH_MAX];
    } result{};
    if (fgetattrlist(fd, &request, &result, sizeof(result), 0) || result.length > sizeof(result))
        return {};
    const auto offset = offsetof(decltype(result), name) + result.name.attr_dataoffset;
    if (offset > result.length || !result.name.attr_length ||
        result.name.attr_length > result.length - offset) return {};
    return std::string(reinterpret_cast<const char*>(&result) + offset, result.name.attr_length - 1);
#else
    struct stat mount{};
    if (fstat(fd, &mount)) return {};
    DIR* dir = opendir("/dev/disk/by-label");
    if (!dir) return {};
    std::string label;
    while (auto* file = readdir(dir)) {
        struct stat device{};
        if (fstatat(dirfd(dir), file->d_name, &device, 0) || !S_ISBLK(device.st_mode) ||
            device.st_rdev != mount.st_dev) continue;
        label = decode_label(file->d_name);
        break;
    }
    closedir(dir);
    return label;
#endif
}
} // namespace ra2::files
