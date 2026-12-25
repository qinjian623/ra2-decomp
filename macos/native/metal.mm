// SPDX-License-Identifier: GPL-3.0-or-later
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstring>
#include "metal.h"
#include "metal_batch.h"
#include "warp.h"

namespace {
id<MTLDevice> device;
bool hidden;
struct Warp {
    float* falloff = nullptr;
    int width = 0, height = 0;
} warp;

// Use the game's own table and preserve the order of the floating point
// operations. At a sample boundary a fused multiply-add can shift a pixel.
const char* source = R"metal(
#include <metal_stdlib>
using namespace metal;
struct Params { int width, height, stride; uint alpha; float phase; };
kernel void timeWarp(constant Params &p [[buffer(0)]],
                     constant uint* off [[buffer(1)]],
                     device uchar* output [[buffer(2)]],
                     const device uchar* input [[buffer(3)]],
                     const device uchar* radius [[buffer(4)]],
                     const device uchar* lut [[buffer(5)]],
                     uint2 index [[thread_position_in_grid]]) {
    device ushort* dst = reinterpret_cast<device ushort*>(output + off[0]);
    const device ushort* src = reinterpret_cast<const device ushort*>(input + off[1]);
    const device float* falloff = reinterpret_cast<const device float*>(radius + off[2]);
    const device float* sine = reinterpret_cast<const device float*>(lut + off[3]);
    int2 pos = int2(index);
    int2 size(p.width, p.height);
    if (any(pos >= size)) return;
    int2 center = size / 2;
    int2 delta = pos - center;
    int2 q = abs(delta);
    float f = falloff[q.y * (center.x + 1) + q.x];
    int t = int(p.phase * f * f * 2607.594482421875f);
    int i = min(8191, ((t >> 1) & 8191) + (t & 1));
    float s = sine[i], c = sine[i + 2048];
    float u = c * delta.x + s * delta.y + center.x;
    float v = c * delta.y - s * delta.x + center.y;
    int2 uv = clamp(int2(u, v), int2(0), size - 1);
    uint pixel = src[uv.y * p.stride + uv.x];
    uint3 rgb(pixel >> 11, (pixel >> 5) & 63u, pixel & 31u);
    rgb += ((uint3(31, 63, 31) - rgb) * p.alpha) >> 8;
    dst[pos.y * p.width + pos.x] = ushort((rgb.r << 11) | (rgb.g << 5) | rgb.b);
}
)metal";

}

namespace ra2::metal {
bool attach(SDL_Renderer* renderer)
{
    @autoreleasepool {
        CAMetalLayer* layer = (__bridge CAMetalLayer*)SDL_GetRenderMetalLayer(renderer);
        if (!layer.device) return SDL_SetError("Metal layer has no GPU");
        auto* formats = static_cast<const SDL_PixelFormat*>(SDL_GetPointerProperty(
            SDL_GetRendererProperties(renderer), SDL_PROP_RENDERER_TEXTURE_FORMATS_POINTER, nullptr));
        for (; formats && *formats != SDL_PIXELFORMAT_UNKNOWN; ++formats) {
            if (*formats == SDL_PIXELFORMAT_RGB565) {
                void* queue = SDL_GetPointerProperty(SDL_GetRendererProperties(renderer), "ra2.metal.queue", nullptr);
                if (!gpu::start((__bridge void*)layer.device, queue))
                    return SDL_SetError("Cannot create the shared Metal draw queue");
                device = layer.device;
                return true;
            }
        }
        return SDL_SetError("Metal renderer missing native RGB565 textures");
    }
}
const char* device_name() { return device.name.UTF8String; }
void detach() { window::release_warp(); gpu::stop(); device = nil; }
void hide_test_window()
{
    hidden = true;
    @autoreleasepool {
        [[NSApplication sharedApplication] setActivationPolicy:NSApplicationActivationPolicyProhibited];
    }
}
bool testing() { return hidden; }
}

namespace ra2::window {
void release_warp() { gpu::release(warp.falloff); warp = {}; }

bool warp_frame(unsigned short* dest, const unsigned short* src, unsigned short alpha,
                int width, int height, int dest_pad, int stride, float phase, const float* sine)
{
    if (!gpu::active() || !dest || !src || !sine || dest_pad || width < 2 || height < 2 ||
        stride < width || stride > 8192 || height > 4320 || !(phase >= 0 && phase <= 1024) ||
        alpha > 255) return false;
    const int cx = width / 2, cy = height / 2;
    const auto radiusBytes = size_t(cx + 1) * (cy + 1) * sizeof(float);
    if (width != warp.width || height != warp.height) {
        release_warp();
        warp.falloff = static_cast<float*>(gpu::allocate(radiusBytes));
        if (!warp.falloff) return false;
        const float radius2 = float(cx * cx + cy * cy);
        for (int y = 0; y <= cy; ++y)
            for (int x = 0; x <= cx; ++x)
                warp.falloff[y * (cx + 1) + x] = (1.f - float(x * x + y * y) / radius2) * 5.f;
        warp.width = width;
        warp.height = height;
    }
    const auto bytes = size_t(width) * height * 2;
    const bool shared = gpu::managed(dest, bytes);
    auto* out = shared ? dest : static_cast<unsigned short*>(gpu::allocate(bytes));
    if (!out) return false;
    struct { int width, height, stride; unsigned alpha; float phase; } p{width, height, stride, alpha, phase};
    const auto srcBytes = size_t((height - 1) * stride + width) * 2;
    bool ok = gpu::dispatch(gpu::Family::effects, source, "timeWarp", width, height, &p, sizeof(p),
                            {{out, bytes, gpu::Access::write}, {src, srcBytes},
                             {warp.falloff, radiusBytes}, {sine, 10240 * sizeof(float)}});
    if (!shared) {
        gpu::sync();
        if (ok) std::memcpy(dest, out, bytes);
        gpu::release(out);
    }
    if (!ok) gpu::fallback(gpu::Family::effects);
    return ok;
}
}
