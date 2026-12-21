// SPDX-License-Identifier: GPL-3.0-or-later
#include "warp.h"
// Include GL before the Win32 compatibility headers define APIENTRY.
#define GL_GLEXT_PROTOTYPES 1
#include <SDL3/SDL_opengl.h>
#include "internal.h"
#include "frame_upload.h"
#include <cstdio>
#include <cstring>
#include <new>

namespace ra2::window {
namespace {
// Each invocation writes a pair of RGB565 pixels. Using the game's own sine
// table keeps the original rounding at the boundary between two source pixels.
constexpr const char* shader = R"glsl(#version 430
layout(local_size_x = 16, local_size_y = 8) in;
layout(std430, binding = 0) readonly buffer InputImage { uint src[]; };
layout(std430, binding = 1) writeonly buffer OutputImage { uint dst[]; };
layout(std430, binding = 2) readonly buffer Radius { float falloff[]; };
layout(std430, binding = 3) readonly buffer Trig { float sine[]; };
layout(location = 0) uniform ivec4 sizePitchAlpha;
layout(location = 1) uniform float phase;

uint samplePixel(ivec2 p)
{
    ivec2 size = sizePitchAlpha.xy;
    ivec2 center = size / 2;
    ivec2 delta = p - center;
    ivec2 q = abs(delta);
    float f = falloff[q.y * (center.x + 1) + q.x];
    // fastmath::sinf/cosf use 8192 samples per turn, rounding odd
    // half-samples up except at the last entry. Phase is nonnegative.
    precise float scaled = phase * f * f * 2607.594482421875;
    int t = int(scaled);
    int i = min(8191, ((t >> 1) & 8191) + (t & 1));
    float s = sine[i], c = sine[i + 2048];
    precise float u = c * delta.x + s * delta.y + center.x;
    precise float v = c * delta.y - s * delta.x + center.y;
    ivec2 uv = clamp(ivec2(u, v), ivec2(0), size - 1);
    int offset = uv.y * sizePitchAlpha.z + uv.x;
    uint pixel = (src[offset >> 1] >> ((offset & 1) * 16)) & 65535u;
    uvec3 rgb = uvec3(pixel >> 11, (pixel >> 5) & 63u, pixel & 31u);
    rgb += ((uvec3(31, 63, 31) - rgb) * uint(sizePitchAlpha.w)) >> 8;
    return (rgb.r << 11) | (rgb.g << 5) | rgb.b;
}

void main()
{
    ivec2 p = ivec2(gl_GlobalInvocationID.xy) * ivec2(2, 1);
    if (any(greaterThanEqual(p, sizePitchAlpha.xy))) return;
    dst[(p.y * sizePitchAlpha.x + p.x) / 2] =
        samplePixel(p) | (samplePixel(p + ivec2(1, 0)) << 16);
}
)glsl";

struct Warp {
    SDL_GLContext context = nullptr;
    GLuint program = 0, buffers[4]{};
    int width = 0, height = 0;
    bool failed = false;
} warp;

#define GL_PROC(name) auto name = reinterpret_cast<decltype(&::gl##name)>(SDL_GL_GetProcAddress("gl" #name))

bool init_program()
{
    GL_PROC(GetString);
    GL_PROC(CreateShaderProgramv);
    GL_PROC(GetProgramiv);
    GL_PROC(GenBuffers);
    if (!GetString || !CreateShaderProgramv || !GetProgramiv || !GenBuffers)
        return false;
    const auto* version = reinterpret_cast<const char*>(GetString(GL_VERSION));
    int major = 0, minor = 0;
    if (!version || std::sscanf(version, "%d.%d", &major, &minor) != 2 ||
        major < 4 || (major == 4 && minor < 3)) return false;
    auto* gpu = gl_device(desktop().renderer);
    if (!gpu || std::strstr(gpu, "llvmpipe") || std::strstr(gpu, "softpipe") ||
        std::strstr(gpu, "Software Rasterizer")) return false;

    warp.program = CreateShaderProgramv(GL_COMPUTE_SHADER, 1, &shader);
    GLint ok = 0;
    if (warp.program) GetProgramiv(warp.program, GL_LINK_STATUS, &ok);
    if (!ok) {
        GL_PROC(GetProgramInfoLog);
        char reason[512]{};
        if (GetProgramInfoLog && warp.program)
            GetProgramInfoLog(warp.program, sizeof(reason), nullptr, reason);
        std::fprintf(stderr, "ra2: using CPU for time warp (%s)\n", reason);
        return false;
    }
    GenBuffers(4, warp.buffers);
    return true;
}

bool compute(unsigned short* dest, const unsigned short* source, unsigned short alpha,
             int width, int height, int stride, float phase, const float* sine)
{
    GL_PROC(GetIntegerv);
    GL_PROC(GetIntegeri_v);
    GL_PROC(GetError);
    GL_PROC(BindBuffer);
    GL_PROC(BindBufferBase);
    GL_PROC(BufferData);
    GL_PROC(GetBufferSubData);
    GL_PROC(UseProgram);
    GL_PROC(Uniform4i);
    GL_PROC(Uniform1f);
    GL_PROC(DispatchCompute);
    GL_PROC(MemoryBarrier);
    if (!GetIntegerv || !GetIntegeri_v || !GetError || !BindBuffer || !BindBufferBase ||
        !BufferData || !GetBufferSubData || !UseProgram || !Uniform4i || !Uniform1f ||
        !DispatchCompute || !MemoryBarrier || GetError() != GL_NO_ERROR) return false;
    if (!warp.program && !init_program()) return false;

    // Never disturb ranges set by another GL user. SDL's OpenGL renderer
    // does not normally bind any shader storage buffers.
    GLint program = 0, binding = 0;
    GetIntegerv(GL_CURRENT_PROGRAM, &program);
    GetIntegerv(GL_SHADER_STORAGE_BUFFER_BINDING, &binding);
    for (GLuint i = 0; i < 4; ++i) {
        GLint previous = 0;
        GetIntegeri_v(GL_SHADER_STORAGE_BUFFER_BINDING, i, &previous);
        if (previous) return false;
    }
    if (GetError() != GL_NO_ERROR) return false;

    constexpr GLenum target = GL_SHADER_STORAGE_BUFFER;
    const int bytes = width * height * 2;
    if (width != warp.width || height != warp.height) {
        // Float division on the GPU can move a sample by one pixel. Precompute
        // a single quadrant with the original CPU operations once per size.
        const int cx = width / 2, cy = height / 2;
        const int count = (cx + 1) * (cy + 1);
        std::unique_ptr<float[]> falloff(new (std::nothrow) float[count]);
        if (!falloff) return false;
        const float radius2 = float(cx * cx + cy * cy);
        for (int y = 0; y <= cy; ++y)
            for (int x = 0; x <= cx; ++x)
                falloff[y * (cx + 1) + x] = (1.0f - float(x * x + y * y) / radius2) * 5.0f;

        BindBuffer(target, warp.buffers[1]);
        BufferData(target, bytes, nullptr, GL_DYNAMIC_READ);
        BindBuffer(target, warp.buffers[2]);
        BufferData(target, count * sizeof(float), falloff.get(), GL_STATIC_DRAW);
        BindBuffer(target, warp.buffers[3]);
        BufferData(target, 10240 * sizeof(float), sine, GL_STATIC_DRAW);
        warp.width = width;
        warp.height = height;
    }
    BindBuffer(target, warp.buffers[0]);
    BufferData(target, stride * height * 2, source, GL_STREAM_DRAW);
    bool ok = GetError() == GL_NO_ERROR;
    if (ok) {
        for (GLuint i = 0; i < 4; ++i) BindBufferBase(target, i, warp.buffers[i]);
        UseProgram(warp.program);
        Uniform4i(0, width, height, stride, alpha);
        Uniform1f(1, phase);
        DispatchCompute((width + 31) / 32, (height + 7) / 8, 1);
        MemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT);
        BindBuffer(target, warp.buffers[1]);
        GetBufferSubData(target, 0, bytes, dest);
        UseProgram(program);
        for (GLuint i = 0; i < 4; ++i) BindBufferBase(target, i, 0);
    }
    BindBuffer(target, binding);
    return ok && GetError() == GL_NO_ERROR;
}
} // namespace

void release_warp()
{
    if (warp.context && SDL_GL_GetCurrentContext() == warp.context) {
        GL_PROC(DeleteBuffers);
        GL_PROC(DeleteProgram);
        if (DeleteBuffers && warp.buffers[0]) DeleteBuffers(4, warp.buffers);
        if (DeleteProgram && warp.program) DeleteProgram(warp.program);
    }
    warp = {};
}
#undef GL_PROC

bool warp_frame(unsigned short* dest, const unsigned short* source, unsigned short alpha,
                int width, int height, int dest_pad, int stride, float phase, const float* sine)
{
    if (!dest || !source || !sine || dest_pad || width < 2 || height < 2 ||
        stride < width || (width & 1) || (stride & 1) || stride > 8192 || height > 4320 ||
        !(phase >= 0 && phase <= 1024) || alpha > 255) return false;
    auto& d = desktop();
    if (!d.renderer || !gl_device(d.renderer) || SDL_GL_GetCurrentWindow() != d.sdl)
        return false;
    auto context = SDL_GL_GetCurrentContext();
    if (context != warp.context) {
        warp = {};
        warp.context = context;
    }
    if (warp.failed || !SDL_FlushRenderer(d.renderer)) return false;
    if (compute(dest, source, alpha, width, height, stride, phase, sine)) return true;
    release_warp();
    warp.context = context;
    warp.failed = true;
    return false;
}
} // namespace ra2::window
