// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <sys/types.h>

namespace ra2::movie {
// A single FFmpeg output pipe. The child can read only a specified range
// of the opened movie through its inherited descriptor, including inside MIX.
class Decoder {
    pid_t pid = -1;
    int output = -1;

public:
    Decoder() = default;
    Decoder(const Decoder&) = delete;
    ~Decoder() { close(); }
    void close();
    bool start(int file, std::int64_t begin, std::int64_t length, bool audio, double seconds);
    bool read_frame(void* data, std::size_t bytes);
    int read_samples(void* data, std::size_t capacity, int timeout_ms = 0);
    bool running() const { return output >= 0; }
};
} // namespace ra2::movie
