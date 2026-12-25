// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <initializer_list>

namespace ra2::gpu {
enum class Family : unsigned { surface, terrain, sprites, voxel, text, cursor, effects, radar, cinematic, count };
enum class Access { read, write, read_write, snapshot, scratch };
struct Arg {
    const void* data;
    std::size_t bytes;
    Access access = Access::read;
};
bool start(void* device = nullptr, void* queue = nullptr);
void stop();
void set_enabled(bool enabled);
bool active();
bool managed(const void* p, std::size_t bytes = 1);
void* allocate(std::size_t bytes);
void release(void* base);
void sync();
// Only a texture on the renderer's own command queue can be presented without
// an intervening CPU wait. A different SDL build can still use upload_frame.
bool present(void* texture, const void* pixels, int width, int height, int pitch);
void touch(const void* p);
void fallback(Family family);
class CursorDraw {
public:
    CursorDraw();
    ~CursorDraw();
    CursorDraw(const CursorDraw&) = delete;
    CursorDraw& operator=(const CursorDraw&) = delete;
};
class DrawLock {
public:
    DrawLock();
    ~DrawLock();
    DrawLock(const DrawLock&) = delete;
    DrawLock& operator=(const DrawLock&) = delete;
};
// buffer(0) = params, buffer(1) = constant uint* byteOffsets.
// Arg i binds buffer(i+2). Add byteOffsets[i] to its uchar* base.
// read accepts host memory, snapshot always copies, writes need managed memory.
// Optional {nullptr,0} binds a zero-filled dummy. Exact width x height grid.
bool dispatch(Family family, const char* msl, const char* function,
              unsigned width, unsigned height, const void* params, std::size_t params_size,
              std::initializer_list<Arg> args);
bool verifying();
class Verify {
public:
    Verify();
    ~Verify();
    Verify(const Verify&) = delete;
    Verify& operator=(const Verify&) = delete;
private:
    void* state_ = nullptr;
};
struct Stats {
    std::uint64_t calls[static_cast<unsigned>(Family::count)]{};
    std::uint64_t pixels[static_cast<unsigned>(Family::count)]{};
    std::uint64_t fallbacks[static_cast<unsigned>(Family::count)]{};
    std::uint64_t comparisons[static_cast<unsigned>(Family::count)]{};
    std::uint64_t mismatches[static_cast<unsigned>(Family::count)]{};
    std::uint64_t uploads{}, submits{}, waits{}, errors{}, direct_frames{}, cpu_frames{}, checked_frames{};
};
Stats stats();
void set_verify(bool enabled);
void report();
}
