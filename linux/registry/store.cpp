// SPDX-License-Identifier: GPL-3.0-or-later
#include "store.h"
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string_view>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace ra2::registry
{
namespace
{
constexpr char file_name[] = "registry";
constexpr std::string_view header = "RA2REG01";

LSTATUS failure()
{
    switch (errno) {
    case EACCES:
    case ELOOP:
    case EROFS:
    case EPERM:
        return ERROR_ACCESS_DENIED;
    case ENOSPC:
    case EDQUOT:
        return ERROR_DISK_FULL;
    case ENOENT:
    case ENOTDIR:
        return ERROR_PATH_NOT_FOUND;
    default:
        return ERROR_REGISTRY_IO_FAILED;
    }
}

struct File {
    int fd;
    ~File()
    {
        if (fd >= 0)
            close(fd);
    }
};

// The game uses small binary and string values, some containing embedded
// NULs. Names and data are length-prefixed, all DWORDs are little-endian.
struct Reader {
    std::string_view data;
    bool number(DWORD &n)
    {
        if (data.size() < 4)
            return false;
        n = 0;
        for (int i = 0; i < 4; ++i)
            n |= DWORD(static_cast<unsigned char>(data[i])) << (8 * i);
        data.remove_prefix(4);
        return true;
    }
    bool string(std::string &out, bool binary = false)
    {
        DWORD n;
        if (!number(n) || n > data.size())
            return false;
        out.assign(data.data(), n);
        data.remove_prefix(n);
        return binary || out.find('\0') == std::string::npos;
    }
    bool decode(Store &store)
    {
        if (data.substr(0, header.size()) != header)
            return false;
        data.remove_prefix(header.size());
        while (!data.empty()) {
            std::string name;
            DWORD count;
            if (!string(name) || name.empty())
                return false;
            auto [it, added] = store.keys.try_emplace(std::move(name));
            Record &r = it->second;
            if (!added || !string(r.class_name) || !number(r.changed.dwLowDateTime) ||
                !number(r.changed.dwHighDateTime) || !number(count))
                return false;
            for (DWORD i = 0; i < count; ++i) {
                Value value;
                std::string label;
                if (!string(label) || !number(value.type) || !string(value.bytes, true) ||
                    !r.values.emplace(std::move(label), std::move(value)).second)
                    return false;
            }
        }
        return true;
    }
};

struct Writer {
    std::string data{header};
    void number(DWORD n)
    {
        for (int i = 0; i < 4; ++i)
            data.push_back(static_cast<char>(n >> (8 * i)));
    }
    void string(const std::string &s)
    {
        number(s.size());
        data.append(s);
    }
    bool encode(const Store &store)
    {
        for (auto &[name, r] : store.keys) {
            string(name);
            string(r.class_name);
            number(r.changed.dwLowDateTime);
            number(r.changed.dwHighDateTime);
            number(r.values.size());
            for (auto &[label, v] : r.values) {
                string(label);
                number(v.type);
                string(v.bytes);
                if (data.size() > max_bytes)
                    return false;
            }
            if (data.size() > max_bytes)
                return false;
        }
        return true;
    }
};
} // namespace

std::string config_directory()
{
    const char *base = std::getenv("XDG_CONFIG_HOME");
    if (base && *base)
        return *base == '/' ? std::string(base) + "/ra2-decomp" : std::string{};
    const char *home = std::getenv("HOME");
    if (!home || *home != '/') return {};
#ifdef __APPLE__
    return std::string(home) + "/Library/Application Support/RA2 Native/Player";
#else
    return std::string(home) + "/.config/ra2-decomp";
#endif
}

Store::~Store()
{
    if (dir >= 0)
        close(dir);
}

LSTATUS Store::load(const std::string &path, bool writing)
{
    const char *readonly = std::getenv("RA2_CONFIG_READONLY");
    if (writing && readonly && !std::strcmp(readonly, "1"))
        return ERROR_ACCESS_DENIED;
    if (path.empty())
        return writing ? ERROR_PATH_NOT_FOUND : ERROR_SUCCESS;

    constexpr int flags = O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW;
    dir = open("/", flags);
    if (dir < 0)
        return failure();
    size_t next;
    for (size_t i = 1; i < path.size(); i = next + 1) {
        next = path.find('/', i);
        if (next == std::string::npos)
            next = path.size();
        std::string part = path.substr(i, next - i);
        if (part.empty() || part == ".")
            continue;
        if (part == "..")
            return ERROR_ACCESS_DENIED;
        int child = openat(dir, part.c_str(), flags);
        if (child < 0 && errno == ENOENT) {
            if (!writing)
                return ERROR_SUCCESS;
            if (mkdirat(dir, part.c_str(), 0700) && errno != EEXIST)
                return failure();
            child = openat(dir, part.c_str(), flags);
        }
        if (child < 0)
            return failure();
        close(dir);
        dir = child;
    }
    while (flock(dir, writing ? LOCK_EX : LOCK_SH)) {
        if (errno != EINTR)
            return failure();
    }
    File file{openat(dir, file_name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    if (file.fd < 0)
        return errno == ENOENT ? ERROR_SUCCESS : failure();
    struct stat st;
    if (fstat(file.fd, &st) != 0)
        return failure();
    if (!S_ISREG(st.st_mode) || st.st_nlink != 1)
        return ERROR_ACCESS_DENIED;
    if (st.st_size <= 0 || st.st_size > static_cast<off_t>(max_bytes))
        return ERROR_BADDB;
    std::string data(st.st_size, '\0');
    for (size_t n = 0; n < data.size();) {
        ssize_t received = read(file.fd, data.data() + n, data.size() - n);
        if (received < 0 && errno == EINTR)
            continue;
        if (received < 0)
            return failure();
        if (!received)
            return ERROR_BADDB;
        n += received;
    }
    return Reader{data}.decode(*this) ? ERROR_SUCCESS : ERROR_BADDB;
}

LSTATUS Store::save() const
{
    Writer out;
    if (!out.encode(*this))
        return ERROR_REGISTRY_QUOTA_LIMIT;
    std::string temp;
    File file{-1};
    for (int attempt = 0; attempt < 16; ++attempt) {
        temp = ".registry-" + std::to_string(getpid()) + "-" + std::to_string(attempt);
        file.fd =
            openat(dir, temp.c_str(), O_CREAT | O_EXCL | O_WRONLY | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (file.fd >= 0)
            break;
        if (errno != EEXIST)
            return failure();
    }
    if (file.fd < 0)
        return ERROR_REGISTRY_IO_FAILED;
    auto discard = [&] {
        auto error = failure();
        unlinkat(dir, temp.c_str(), 0);
        return error;
    };
    for (size_t n = 0; n < out.data.size();) {
        ssize_t sent = write(file.fd, out.data.data() + n, out.data.size() - n);
        if (sent < 0 && errno == EINTR)
            continue;
        if (sent <= 0)
            return discard();
        n += sent;
    }
    if (fsync(file.fd) || renameat(dir, temp.c_str(), dir, file_name))
        return discard();
    return fsync(dir) ? failure() : ERROR_SUCCESS;
}
} // namespace ra2::registry
