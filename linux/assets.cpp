// SPDX-License-Identifier: GPL-3.0-or-later
#include "assets.h"
#include "map_preview.h"
#include "mix.h"
#ifdef RA2_PREVIEW_GAME_FILES
#include "ra2_files.h"
#else
#include <filesystem>
#include <fstream>
#endif
#include <cstring>
#include <stdexcept>
#include <string>

void rgb24_to_rgb555(unsigned char *, int, int, int);

namespace ra2
{
Bytes read_asset(const char *path)
{
    if (std::strchr(path, ':'))
        return read_mix_asset(path);
#ifdef RA2_PREVIEW_GAME_FILES
    BufferIOFileClass file(path);
    if (!file.Open(FileClass::READ))
        throw std::runtime_error(std::string("Cannot open ") + path);
    const int length = file.Size();
#else
    // The standalone viewer only needs regular files. No game mounts or save directories.
    std::error_code error;
    if (!std::filesystem::is_regular_file(path, error))
        throw std::runtime_error(std::string("Cannot open ") + path);
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file)
        throw std::runtime_error(std::string("Cannot open ") + path);
    const std::streamoff length = file.tellg();
    file.seekg(0);
#endif
    if (length < 1 || length > int(MixArchive::default_limit))
        throw std::runtime_error(std::string("Invalid asset size: ") + path);
    Bytes data(length);
#ifdef RA2_PREVIEW_GAME_FILES
    if (file.Read(data.data(), length) != length)
#else
    if (!file.read(reinterpret_cast<char *>(data.data()), length))
#endif
        throw std::runtime_error(std::string("Cannot read ") + path);
    return data;
}

Frame map_frame(const Bytes &data)
{
    auto preview = read_map_preview(data);
    Frame frame{preview.width, preview.height,
                std::vector<std::uint16_t>((preview.rgb.size() + 1) / 2)};
    std::memcpy(frame.pixels.data(), preview.rgb.data(), preview.rgb.size());
    rgb24_to_rgb555(reinterpret_cast<unsigned char *>(frame.pixels.data()), frame.height,
                    frame.width, 1);
    frame.pixels.resize(frame.width * frame.height);
    return frame;
}
} // namespace ra2
