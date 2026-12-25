// SPDX-License-Identifier: GPL-3.0-or-later
#import <Metal/Metal.h>
#include "surface_ops.h"
#include "metal_profile.h"
#include <execinfo.h>
#include <mach-o/dyld.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace ra2::gpu {
namespace {
constexpr unsigned families = unsigned(Family::count);
constexpr const char* labels[] = {"surface", "terrain", "sprites", "voxel", "text", "cursor", "effects", "radar", "cinematic"};
static_assert(std::size(labels) == families);
constexpr size_t maxArgs = 24;
constexpr size_t page = 4 * 1024 * 1024;

struct Storage {
    id<MTLBuffer> buffer = nil;
    std::uint64_t epoch = 0;
};
struct Binding {
    id<MTLBuffer> buffer = nil;
    unsigned offset = 0;
};
struct Upload {
    Binding binding;
    size_t length;
};
struct Mirror {
    id<MTLBuffer> original;
    id<MTLBuffer> copy;
    size_t first;
    size_t last;

    // A glyph or a tile may touch a few rows of a multi-megabyte surface.
    // Expand only into untouched ranges, preserving earlier GPU work if a
    // later dispatch within this Verify scope uses more of the same buffer.
    void include(size_t off, size_t bytes) {
        const auto* from = static_cast<const unsigned char*>(original.contents);
        auto* to = static_cast<unsigned char*>(copy.contents);
        if (off < first) {
            std::memcpy(to + off, from + off, first - off);
            first = off;
        }
        if (off + bytes > last) {
            std::memcpy(to + last, from + last, off + bytes - last);
            last = off + bytes;
        }
    }
};
struct Check {
    Check* parent;
    Family family{};
    const char* name = nullptr;
    std::vector<Mirror> mirrors;
    unsigned width = 0, height = 0;
    std::array<unsigned, 4> args{};
};
thread_local Check* check = nullptr;
thread_local unsigned drawLocks = 0, cursorDraws = 0, references = 0;
std::atomic_bool running{false}, enabled{true}, compare{false};

struct Flight {
    std::uint64_t epoch;
    id<MTLCommandBuffer> command;
    std::vector<id<MTLBuffer>> buffers;
};
struct State {
    std::mutex mutex;
    id<MTLDevice> device = nil;
    id<MTLCommandQueue> queue = nil;
    id<MTLCommandBuffer> command = nil;
    id<MTLComputeCommandEncoder> encoder = nil;
    id<MTLComputePipelineState> selected = nil;
    id<MTLBuffer> dummy = nil;
    std::map<uintptr_t, Storage> storage;
    std::unordered_map<std::string, id<MTLComputePipelineState>> programs;
    std::unordered_map<const char*, id<MTLLibrary>> libraries;
    std::vector<id<MTLBuffer>> staging;
    std::unordered_map<const void*, Upload> uploaded;
    std::vector<id<MTLBuffer>> recycled;
    id<MTLBuffer> readback = nil;
    size_t which = 0, used = 0;
    std::deque<Flight> submitted;
    std::uint64_t epoch = 1;
    bool displayQueue = false;
    Stats counters{};
    bool trace = false;
    using Trace = std::array<std::uintptr_t, 6>;
    std::map<Trace, unsigned> waitSites;

    Storage* lookup(const void* p, size_t bytes, unsigned* offset = nullptr) {
        const auto address = reinterpret_cast<uintptr_t>(p);
        auto it = storage.upper_bound(address);
        if (!p || !bytes || it == storage.begin()) return nullptr;
        --it;
        const auto diff = address - it->first;
        const auto length = it->second.buffer.length;
        if (diff >= length || bytes > length - diff) return nullptr;
        if (offset) *offset = unsigned(diff);
        return &it->second;
    }

    id<MTLBuffer> make(size_t bytes) {
        if (!bytes || bytes > UINT32_MAX || bytes > device.maxBufferLength) return nil;
        return [device newBufferWithLength:bytes options:MTLResourceStorageModeShared];
    }

    id<MTLComputePipelineState> pipeline(const char* source, const char* name) {
        auto [it, added] = programs.try_emplace(name, nil);
        if (!added) return it->second;
        @autoreleasepool {
            NSError* error = nil;
            auto [lib, first] = libraries.try_emplace(source, nil);
            if (first) {
                auto options = [MTLCompileOptions new];
                options.fastMathEnabled = NO;
                lib->second = [device newLibraryWithSource:[NSString stringWithUTF8String:source]
                                                   options:options error:&error];
            }
            auto function = [lib->second newFunctionWithName:[NSString stringWithUTF8String:name]];
            if (function)
                it->second = [device newComputePipelineStateWithFunction:function error:&error];
            if (!it->second) {
                ++counters.errors;
                std::fprintf(stderr, "ra2: Metal kernel %s: %s\n", name,
                             error ? error.localizedDescription.UTF8String : "function unavailable");
            }
        }
        return it->second;
    }

    bool begin() {
        if (encoder) return true;
        @autoreleasepool {
            command = [queue commandBuffer];
            encoder = [command computeCommandEncoderWithDispatchType:MTLDispatchTypeSerial];
            if (encoder) return true;
            command = nil;
            ++counters.errors;
            return false;
        }
    }

    void collect(std::uint64_t through) {
        bool failed = false;
        while (!submitted.empty()) {
            auto& front = submitted.front();
            if (front.command.status < MTLCommandBufferStatusCompleted) {
                if (front.epoch > through) break;
                [front.command waitUntilCompleted];
                ++counters.waits;
                if (trace) {
                    void* frames[9]{};
                    const int size = backtrace(frames, 9);
                    Trace t{};
                    for (int i = 3; i < size; ++i)
                        t[i - 3] = reinterpret_cast<uintptr_t>(frames[i]) - _dyld_get_image_vmaddr_slide(0) - 4;
                    ++waitSites[t];
                }
            }
            if (front.command.status != MTLCommandBufferStatusCompleted) {
                ++counters.errors;
                std::fprintf(stderr, "ra2: Metal command failed: %s\n",
                             front.command.error.localizedDescription.UTF8String);
                failed = true;
                through = UINT64_MAX;
            }
            if (staging.empty() && front.buffers.size() <= 3 &&
                std::all_of(front.buffers.begin(), front.buffers.end(),
                            [](id<MTLBuffer> b) { return b.length <= page; }))
                staging = std::move(front.buffers);
            submitted.pop_front();
        }
        if (failed) {
            // No CPU access may resume until all retained shared buffers are
            // idle. Uncommitted work may reference a partially written frame.
            [encoder endEncoding];
            encoder = nil;
            selected = nil;
            command = nil;
            uploaded.clear();
            staging.clear();
            which = used = 0;
            ++epoch;
            running = false;
        }
    }

    void finish(bool wait = true) {
        @autoreleasepool {
            if (command) {
                [encoder endEncoding];
                selected = nil;
                encoder = nil;
                [command commit];
                ++counters.submits;
                submitted.push_back({epoch++, command, std::move(staging)});
                command = nil;
                staging.clear();
                uploaded.clear();
                which = used = 0;
            }
            // Leave two frames in flight. SDL samples the texture later on
            // this same queue, so the next blit cannot overtake presentation.
            collect(wait ? epoch : submitted.size() > 2 ? submitted.front().epoch : 0);
        }
    }

    Binding upload(const Arg& arg) {
        const auto bytes = arg.bytes;
        // The original engine mutates palettes in place. Pointer identity alone
        // cannot establish that a previous upload is still valid.
        if (bytes >= 256) {
            auto it = uploaded.find(arg.data);
            if (it != uploaded.end() && it->second.length == bytes) {
                const auto& prev = it->second.binding;
                if (!std::memcmp(static_cast<const char*>(prev.buffer.contents) + prev.offset, arg.data, bytes))
                    return prev;
            }
        }
        while (which < staging.size() && (used > staging[which].length ||
               bytes > staging[which].length - used)) {
            ++which;
            used = 0;
        }
        if (which == staging.size()) {
            auto buffer = make(std::max(page, bytes));
            if (!buffer) return {};
            staging.push_back(buffer);
        }
        const Binding item{staging[which], unsigned(used)};
        std::memcpy(static_cast<char*>(item.buffer.contents) + used, arg.data, bytes);
        used += (bytes + 15) & ~size_t(15);
        counters.uploads += bytes;
        if (bytes >= 256) uploaded.insert_or_assign(arg.data, Upload{item, bytes});
        return item;
    }

    // In diagnostic mode only, the original code writes the real surface.
    // All aliases of each destination, including source views, use its twin.
    bool mirror(id<MTLBuffer> original, unsigned off) {
        for (auto& m : check->mirrors)
            if (m.original == original) return true;
        auto it = std::find_if(recycled.begin(), recycled.end(), [&](id<MTLBuffer> b) {
            return b.length == original.length;
        });
        @autoreleasepool {
            auto copy = it == recycled.end() ? make(original.length) : *it;
            if (!copy) return false;
            if (it != recycled.end()) recycled.erase(it);
            check->mirrors.push_back({original, copy, off, off});
        }
        return true;
    }
};

// Surface destructors can outlive the SDL window and global engine objects.
State& state() {
    static State* value = new State;
    return *value;
}
}

bool start(void* device, void* queue)
{
    auto& s = state();
    std::lock_guard lock(s.mutex);
    if (!enabled) return true;
    @autoreleasepool {
        id<MTLDevice> d = device ? (__bridge id<MTLDevice>)device : MTLCreateSystemDefaultDevice();
        if (!d || !d.hasUnifiedMemory) return false;
        if (running) return s.device == d;
        if (!s.storage.empty() && s.storage.begin()->second.buffer.device != d) return false;
        s.device = d;
        s.displayQueue = queue != nullptr;
        s.queue = queue ? (__bridge id<MTLCommandQueue>)queue : [d newCommandQueue];
        s.dummy = s.make(256);
        if (!s.dummy || !s.queue || s.queue.device != d) return false;
        std::memset(s.dummy.contents, 0, s.dummy.length);
        running = true;
        return true;
    }
}

void stop()
{
    auto& s = state();
    std::lock_guard lock(s.mutex);
    s.finish();
    running = false;
    s.programs.clear();
    s.libraries.clear();
    s.uploaded.clear();
    s.staging.clear();
    s.recycled.clear();
    s.readback = nil;
    s.dummy = nil;
    s.displayQueue = false;
    s.queue = nil;
    s.device = nil;
}

void set_enabled(bool value) { enabled = value; if (!value) stop(); }
Reference::Reference() { ++references; }
Reference::~Reference() { --references; }
bool active() { return running.load(std::memory_order_relaxed) && !references; }
bool verifying() { return compare.load(std::memory_order_relaxed) && active(); }
void set_verify(bool value) { sync(); compare = value; }

void* allocate(size_t bytes)
{
    if (!active() || !bytes) return nullptr;
    auto& s = state();
    std::lock_guard lock(s.mutex);
    auto buffer = s.make(bytes);
    if (!buffer) return nullptr;
    auto* base = buffer.contents;
    std::memset(base, 0, bytes);
    s.storage.emplace(reinterpret_cast<uintptr_t>(base), Storage{buffer});
    return base;
}
void release(void* base)
{
    if (!base) return;
    auto& s = state();
    std::lock_guard lock(s.mutex);
    // Encoded commands retain their MTLBuffers until completion.
    s.storage.erase(reinterpret_cast<uintptr_t>(base));
}
bool managed(const void* p, size_t bytes)
{
    if (!p) return false;
    auto& s = state();
    std::lock_guard lock(s.mutex);
    return s.lookup(p, bytes) != nullptr;
}
void sync()
{
    auto& s = state();
    std::lock_guard lock(s.mutex);
    s.finish();
}
void touch(const void* p)
{
    if (!active() || drawLocks || !p) return;
    auto& s = state();
    std::lock_guard lock(s.mutex);
    if (s.command || !s.submitted.empty()) {
        auto* b = s.lookup(p, 1);
        if (b && b->epoch == s.epoch) s.finish();
        else if (b && !s.submitted.empty() && b->epoch >= s.submitted.front().epoch)
            s.collect(b->epoch);
    }
}
bool present(void* texture, const void* pixels, int width, int height, int pitch)
{
    if (!active()) return false;
    auto& s = state();
    std::lock_guard lock(s.mutex);
    @autoreleasepool {
        auto target = (__bridge id<MTLTexture>)texture;
        unsigned offset = 0;
        const auto bytes = size_t(height - 1) * pitch + size_t(width) * 2;
        auto* block = s.lookup(pixels, bytes, &offset);
        if (!s.displayQueue || !target || !block || target.device != s.device ||
            width <= 0 || height <= 0 || pitch < 2 * width ||
            target.pixelFormat != MTLPixelFormatB5G6R5Unorm ||
            target.width != unsigned(width) || target.height != unsigned(height)) {
            ++s.counters.cpu_frames;
            s.finish();
            return false;
        }
        if (!s.command) s.command = [s.queue commandBuffer];
        [s.encoder endEncoding];
        s.encoder = nil;
        s.selected = nil;
        auto blit = [s.command blitCommandEncoder];
        if (!blit) {
            ++s.counters.cpu_frames;
            s.finish();
            return false;
        }
        [blit copyFromBuffer:block->buffer sourceOffset:offset sourceBytesPerRow:pitch
            sourceBytesPerImage:0 sourceSize:MTLSizeMake(width, height, 1)
            toTexture:target destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
        // Only --verify-metal reads back the actual game texture. Keep both
        // passes on the presentation queue, before scaling or window overlays.
        const bool verify = verifying();
        if (verify) {
            if (s.readback.length < bytes) s.readback = s.make(bytes);
            if (s.readback) {
                [blit copyFromTexture:target sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
                    sourceSize:MTLSizeMake(width, height, 1) toBuffer:s.readback destinationOffset:0
                    destinationBytesPerRow:pitch destinationBytesPerImage:0];
            } else ++s.counters.errors;
        }
        [blit endEncoding];
        block->epoch = s.epoch;
        ++s.counters.direct_frames;
        s.finish(verify);
        if (verify && s.readback) {
            ++s.counters.checked_frames;
            for (int y = 0; y < height; ++y) {
                const auto* expected = static_cast<const unsigned char*>(pixels) + size_t(y) * pitch;
                const auto* result = static_cast<const unsigned char*>(s.readback.contents) + size_t(y) * pitch;
                if (std::memcmp(expected, result, size_t(width) * 2)) {
                    ++s.counters.errors;
                    std::fprintf(stderr, "ra2: Metal texture mismatch frame=%llu row=%d\n",
                                 s.counters.checked_frames, y);
                    break;
                }
            }
        }
        return true;
    }
}
void fallback(Family family)
{
    if (!active()) return;
    auto& s = state();
    std::lock_guard lock(s.mutex);
    const auto f = unsigned(cursorDraws ? Family::cursor : family);
    if (++s.counters.fallbacks[f] <= 8 && s.trace) {
        void* frames[8]{};
        const int n = backtrace(frames, 8);
        std::fprintf(stderr, "ra2: Metal fallback-site %s", labels[f]);
        for (int i = 1; i < n; ++i) {
            auto pc = reinterpret_cast<uintptr_t>(frames[i]) - _dyld_get_image_vmaddr_slide(0) - 4;
            std::fprintf(stderr, " 0x%lx", (unsigned long)pc);
        }
        std::fputc('\n', stderr);
    }
    s.finish();
}
CursorDraw::CursorDraw() { ++cursorDraws; }
CursorDraw::~CursorDraw() { --cursorDraws; }
DrawLock::DrawLock() { ++drawLocks; }
DrawLock::~DrawLock() { --drawLocks; }

bool dispatch(Family family, const char* msl, const char* function,
              unsigned width, unsigned height, const void* params, size_t paramsSize,
              std::initializer_list<Arg> args)
{
    if (!active() || unsigned(family) >= families || !msl || !function || !*function ||
        !width || !height || args.size() > maxArgs || paramsSize > 4096 || (paramsSize && !params))
        return false;
    auto& s = state();
    std::lock_guard lock(s.mutex);
    if (!active()) return false;
    auto pipeline = s.pipeline(msl, function);
    if (!pipeline) return false;
    std::array<unsigned, maxArgs> offsets{};
    std::array<Storage*, maxArgs> blocks{};
    std::array<id<MTLBuffer>, maxArgs> buffers{};
    size_t i = 0;
    for (const auto& arg : args) {
        if (!arg.data && !arg.bytes) {
            buffers[i++] = s.dummy;
            continue;
        }
        if (!arg.data || !arg.bytes || arg.bytes > UINT32_MAX) return false;
        auto* b = s.lookup(arg.data, arg.bytes, &offsets[i]);
        if (!b && ((arg.access != Access::read && arg.access != Access::snapshot) ||
                   s.lookup(arg.data, 1))) return false;
        blocks[i++] = b;
    }
    if (check) {
        if (!check->name) s.finish();
        i = 0;
        for (const auto& arg : args) {
            if ((arg.access == Access::write || arg.access == Access::read_write) && blocks[i] &&
                !s.mirror(blocks[i]->buffer, offsets[i])) return false;
            ++i;
        }
    }
    if (!s.begin()) return false;
    i = 0;
    for (const auto& arg : args) {
        if (auto* b = blocks[i]) {
            buffers[i] = b->buffer;
            if (check && arg.access != Access::scratch)
                for (auto& m : check->mirrors)
                    if (m.original == b->buffer) {
                        // Include source aliases before taking an overlap snapshot.
                        m.include(offsets[i], arg.bytes);
                        buffers[i] = m.copy;
                        break;
                    }
            if (arg.access == Access::snapshot) {
                // Overlapping copies must observe the pre-draw contents, even
                // when earlier commands have not reached the GPU yet.
                @autoreleasepool {
                    auto copy = s.make(arg.bytes);
                    if (!copy) return false;
                    [s.encoder endEncoding];
                    s.encoder = nil;
                    s.selected = nil;
                    auto blit = [s.command blitCommandEncoder];
                    if (!blit) { s.finish(); return false; }
                    [blit copyFromBuffer:buffers[i] sourceOffset:offsets[i] toBuffer:copy
                       destinationOffset:0 size:arg.bytes];
                    [blit endEncoding];
                    s.encoder = [s.command computeCommandEncoderWithDispatchType:MTLDispatchTypeSerial];
                    if (!s.encoder) { s.finish(); return false; }
                    buffers[i] = copy;
                    offsets[i] = 0;
                }
            }
            b->epoch = s.epoch;
        } else if (arg.data) {
            const auto item = s.upload(arg);
            if (!item.buffer) return false;
            buffers[i] = item.buffer;
            offsets[i] = item.offset;
        }
        ++i;
    }
    if (s.selected != pipeline) {
        [s.encoder setComputePipelineState:pipeline];
        s.selected = pipeline;
    }
    if (paramsSize) [s.encoder setBytes:params length:paramsSize atIndex:0];
    else [s.encoder setBuffer:s.dummy offset:0 atIndex:0];
    [s.encoder setBytes:offsets.data() length:std::max(size_t(1), args.size()) * sizeof(unsigned) atIndex:1];
    for (size_t n = 0; n != args.size(); ++n)
        [s.encoder setBuffer:buffers[n] offset:0 atIndex:n + 2];
    const NSUInteger x = std::min<NSUInteger>(width, std::min<NSUInteger>(128, pipeline.maxTotalThreadsPerThreadgroup));
    const NSUInteger y = std::min<NSUInteger>(height, std::min<NSUInteger>(128, pipeline.maxTotalThreadsPerThreadgroup) / x);
    [s.encoder dispatchThreads:MTLSizeMake(width, height, 1) threadsPerThreadgroup:MTLSizeMake(x, y, 1)];
    if (cursorDraws) family = Family::cursor;
    ++s.counters.calls[unsigned(family)];
    s.counters.pixels[unsigned(family)] += std::uint64_t(width) * height;
    if (check) {
        check->family = family;
        check->name = function;
        check->width = width;
        check->height = height;
        if (paramsSize) std::memcpy(check->args.data(), params, std::min(paramsSize, sizeof(check->args)));
    }
    return true;
}

Verify::Verify()
{
    if (verifying()) {
        check = new Check{check};
        state_ = check;
    }
}
Verify::~Verify()
{
    if (!state_) return;
    auto* c = static_cast<Check*>(state_);
    check = c->parent;
    if (c->name && !c->mirrors.empty()) {
        auto& s = state();
        std::lock_guard lock(s.mutex);
        s.finish();
        unsigned f = unsigned(c->family);
        ++s.counters.comparisons[f];
        bool mismatch = false;
        for (const auto& m : c->mirrors) {
            const auto* cpu = static_cast<const unsigned char*>(m.original.contents);
            const auto* gpu = static_cast<const unsigned char*>(m.copy.contents);
            if (std::memcmp(cpu + m.first, gpu + m.first, m.last - m.first)) {
                mismatch = true;
                if (s.counters.mismatches[f] < 12) {
                    size_t pos = m.first;
                    while (pos < m.last && cpu[pos] == gpu[pos]) ++pos;
                    std::fprintf(stderr, "ra2: Metal mismatch %s %s check=%llu byte=%zu range=%zu..%zu cpu=%02x gpu=%02x\n",
                                 labels[f], c->name, s.counters.comparisons[f], pos, m.first, m.last, cpu[pos], gpu[pos]);
                    void* frames[8]{};
                    int n = backtrace(frames, 8);
                    std::fprintf(stderr, "ra2: Metal mismatch-site %ux%u %u/%u/%u/%u", c->width, c->height,
                                 c->args[0], c->args[1], c->args[2], c->args[3]);
                    for (int i = 1; i < n; ++i) {
                        auto pc = reinterpret_cast<uintptr_t>(frames[i]) - _dyld_get_image_vmaddr_slide(0) - 4;
                        std::fprintf(stderr, " 0x%lx", (unsigned long)pc);
                    }
                    std::fputc('\n', stderr);
                }
            }
            // Keep recently used sizes when switching between the shell and
            // battle. Retaining only the first 12 sizes forces an allocation
            // for every draw after the resolution changes.
            if (s.recycled.size() == 12) s.recycled.erase(s.recycled.begin());
            s.recycled.push_back(m.copy);
        }
        if (mismatch) ++s.counters.mismatches[f];
    }
    delete c;
}

Stats stats()
{
    auto& s = state();
    std::lock_guard lock(s.mutex);
    return s.counters;
}

void trace_waits()
{
    auto& s = state();
    std::lock_guard lock(s.mutex);
    s.trace = true;
}
void report()
{
    sync();
    const auto c = stats();
    auto& s = state();
    std::lock_guard lock(s.mutex);
    if (s.trace) {
        std::vector<std::pair<unsigned, State::Trace>> sites;
        for (const auto& e : s.waitSites) sites.emplace_back(e.second, e.first);
        std::sort(sites.rbegin(), sites.rend());
        if (sites.size() > 20) sites.resize(20);
        for (const auto& site : sites) {
            std::fprintf(stderr, "ra2: Metal wait-site %u", site.first);
            for (const auto& pc : site.second) std::fprintf(stderr, " 0x%lx", (unsigned long)pc);
            std::fputc('\n', stderr);
        }
    }
    for (unsigned i = 0; i < families; ++i)
        std::fprintf(stderr, "ra2: Metal %s calls=%llu threads=%llu fallback=%llu checked=%llu mismatch=%llu\n",
                     labels[i], c.calls[i], c.pixels[i], c.fallbacks[i], c.comparisons[i], c.mismatches[i]);
    std::fprintf(stderr, "ra2: Metal direct_frames=%llu cpu_frames=%llu checked_frames=%llu\n",
                 c.direct_frames, c.cpu_frames, c.checked_frames);
    std::fprintf(stderr, "ra2: Metal uploads=%llu submits=%llu waits=%llu errors=%llu\n",
                 c.uploads, c.submits, c.waits, c.errors);
}
} // namespace ra2::gpu
