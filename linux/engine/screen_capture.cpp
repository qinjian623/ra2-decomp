// SPDX-License-Identifier: GPL-3.0-or-later
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string_view>
#include <vector>
#include <fcntl.h>
#include <unistd.h>

#include "always.h"
#include "pcx.h"
#include "ramfile.h"
#include "linux_capture.h"
#include "../window/capture.h"

namespace ra2::game {
namespace {
namespace fs = std::filesystem;

bool publish(const void* bytes, size_t size)
{
    const char* data = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    fs::path root;
    if (data && *data) root = data;
    else if (home && *home) root = fs::path(home) / ".local/share";
    if (!root.is_absolute()) return false;
    root /= "ra2-decomp/screenshots";
    fs::create_directories(root);

    // Different windows can take pictures concurrently. Never truncate a
    // previous capture, even if this process is starting at zero again.
    static unsigned next = 0;
    for (; next < 1000000; ++next) {
        char filename[24];
        std::snprintf(filename, sizeof(filename), "SCRN%04u.pcx", next);
        const auto target = root / filename;
        int fd = open(target.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return false;
        }
        ++next;
        size_t offset = 0;
        while (offset < size) {
            const auto n = write(fd, static_cast<const char*>(bytes) + offset, size - offset);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            offset += size_t(n);
        }
        if (close(fd) || offset != size) {
            unlink(target.c_str());
            return false;
        }
        std::printf("ra2: saved screenshot %s\n", target.c_str());
        return true;
    }
    return false;
}
} // namespace

bool capture_screen() try
{
    const auto* readonly = std::getenv("RA2_CONFIG_READONLY");
    if (readonly && std::string_view(readonly) == "1") return false;
    std::vector<unsigned short> pixels;
    int width, height;
    if (!window::capture_frame(pixels, width, height)) return false;
    BSurface screen(width, height, 2, pixels.data());
    // Each channel can use up to two bytes of RLE per pixel. The original
    // writer returns false on success and appends a single 0x0c byte.
    std::vector<unsigned char> output(sizeof(PCX_HEADER) + 6 * pixels.size() + 1);
    RAMFileClass file(output.data(), int(output.size()));
    if (Write_PCX_File(file, screen, nullptr) || file.Size() <= int(sizeof(PCX_HEADER))) return false;
    return publish(output.data(), file.Size());
} catch (const std::exception& error) {
    std::fprintf(stderr, "ra2: screenshot failed: %s\n", error.what());
    return false;
}
} // namespace ra2::game
