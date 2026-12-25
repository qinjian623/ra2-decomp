// SPDX-License-Identifier: GPL-3.0-or-later
// Run DirectDraw's real output callback through the same Metal renderer the
// game uses. Read from a private target, never another window or the desktop.
#include "metal.h"
#include "surface_ops.h"
#include "particles.h"
#include "voxel/raster.h"
#include "voxel/voxel.h"
#include "frame_upload.h"
#include "warp.h"
#include <windows.h>
#include <ddraw.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
using namespace ra2::window;
#define CHECK(x) do { if (!(x)) { \
    std::fprintf(stderr,"line %d: %s failed (%s)\n",__LINE__,#x,SDL_GetError()); return false; \
} } while (false)

#include "test_surfaces.inc"
#include "voxel/test.inc"

struct Output {
    SDL_Renderer* renderer;
    SDL_Texture* frame = nullptr;
    int calls = 0;
    bool failed = false;

    bool readback(const void* data, int width, int height, int pitch, const Ra2Region* rects, int count)
    {
        if (calls) CHECK(rects && count == 2);
        CHECK(upload_frame(renderer, frame, width, height, data, pitch, rects, count));
        CHECK(frame && frame->format == SDL_PIXELFORMAT_RGB565);
        CHECK(SDL_SetTextureScaleMode(frame, SDL_SCALEMODE_NEAREST));
        CHECK(SDL_RenderTexture(renderer, frame, nullptr, nullptr));
        auto* image = SDL_RenderReadPixels(renderer, nullptr);
        CHECK(image && image->w == width && image->h == height);
        std::vector<Uint16> pixels(width * height);
        CHECK(SDL_ConvertPixels(width, height, image->format, image->pixels, image->pitch,
                                SDL_PIXELFORMAT_RGB565, pixels.data(), width * 2));
        SDL_DestroySurface(image);
        for (int y = 0; y < height; ++y)
            CHECK(!std::memcmp(&pixels[y * width], static_cast<const Uint8*>(data) + y * pitch, width * 2));
        ++calls;
        return true;
    }

    static int present(void* ctx, const void* data, int w, int h, int pitch, const Ra2Region* rects, int count)
    {
        auto& out = *static_cast<Output*>(ctx);
        if (!out.readback(data, w, h, pitch, rects, count)) out.failed = true;
        return !out.failed;
    }
};

bool display(SDL_Renderer* renderer, int w, int h)
{
    std::vector<Uint16> src(w * h);
    for (size_t i = 0; i < src.size(); ++i) src[i] = static_cast<Uint16>(i);
    auto* target = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    CHECK(target && SDL_SetRenderTarget(renderer, target));
    Output out{renderer};
    CHECK(ra2_ddraw_set_output(w, h, Output::present, nullptr, &out));
    IDirectDraw* dd = nullptr;
    CHECK(DirectDrawCreate(nullptr, &dd, nullptr) == DD_OK && dd);
    CHECK(dd->SetDisplayMode(w, h, 16) == DD_OK);
    IDirectDrawSurface* screen = nullptr;
    DDSURFACEDESC d{};
    d.dwSize = sizeof(d);
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    CHECK(dd->CreateSurface(&d, &screen, nullptr) == DD_OK && screen);
    d = {};
    d.dwSize = sizeof(d);
    CHECK(screen->Lock(nullptr, &d, DDLOCK_WAIT, nullptr) == DD_OK);
    CHECK(d.lPitch >= w * 2 && int(d.dwHeight) == h);
    for (int y = 0; y < h; ++y)
        std::memcpy(static_cast<char*>(d.lpSurface) + y * d.lPitch, src.data() + w * y, w * 2);
    CHECK(screen->Unlock(d.lpSurface) == DD_OK);
    const Ra2Region rects[] = {{0, 0, 7, 9}, {w - 13, h - 8, 13, 8}};
    for (int i = 0; i < 2; ++i) {
        ra2_ddraw_begin_frame();
        {
            ra2::ddraw::DisplayFrame frame;
            for (auto r : rects) {
                ra2::ddraw::CursorPixels mark(r);
                CHECK(screen->Lock(nullptr, &d, DDLOCK_WAIT, nullptr) == DD_OK);
                for (int y = r.y; y < r.y + r.h; ++y) {
                    auto* row = reinterpret_cast<Uint16*>(static_cast<char*>(d.lpSurface) + y * d.lPitch);
                    for (int x = r.x; x < r.x + r.w; ++x) row[x] ^= 0xffff;
                }
                CHECK(screen->Unlock(d.lpSurface) == DD_OK);
            }
        }
        CHECK(ra2_ddraw_end_frame());
    }
    CHECK(screen->Release() == 0 && dd->Release() == 0);
    CHECK(ra2_ddraw_set_output(0, 0, nullptr, nullptr, nullptr));
    CHECK(!out.failed && out.calls == 3);
    CHECK(SDL_SetRenderTarget(renderer, nullptr));
    SDL_DestroyTexture(out.frame);
    SDL_DestroyTexture(target);
    std::printf("Metal: %dx%d, all RGB565 values, two dirty rectangles and restore OK\n", w, h);
    return true;
}

bool time_warp()
{
    constexpr int w = 122, h = 67, pitch = w + 6;
    std::vector<unsigned short> source(pitch * h), dest(w * h, 0x1234);
    std::vector<float> sine(10240);
    for (int i = 0; i < pitch * h; ++i) source[i] = static_cast<unsigned short>(i * 593);
    for (int i = 0; i < 10240; ++i) sine[i] = std::sin(i * (3.141592653589793 / 4096));
    auto draw = [&](float phase, int pad) {
        return warp_frame(dest.data(), source.data(), 137, w, h, pad, pitch, phase, sine.data());
    };
    CHECK(!draw(0, 2));
    CHECK(!draw(-1, 0));
    CHECK(std::all_of(dest.begin(), dest.end(), [](auto p) { return p == 0x1234; }));
    CHECK(draw(0, 0));
    constexpr int cx = w / 2, cy = h / 2;
    for (float phase : {0.0f, 0.192f, 1.64f}) {
        // The source surface is repainted halfway through the effect.
        std::reverse(source.begin(), source.end());
        CHECK(draw(phase, 0));
        for (int y = -cy; y < h - cy; ++y) {
            for (int x = -cx; x < w - cx; ++x) {
                float f = (1.0f - float(x * x + y * y) / (cx * cx + cy * cy)) * 5;
                int t = int(phase * f * f * float(8192 / 3.141592653589793));
                int i = std::min(8191, (t / 2) % 8192 + (t % 2));
                float s = sine[i], c = sine[i + 2048];
                int u = std::clamp(int(c * x + s * y + cx), 0, w - 1);
                int v = std::clamp(int(c * y - s * x + cy), 0, h - 1);
                int p = source[v * pitch + u];
                auto fade = [](int a, int max) { return a + ((max - a) * 137 >> 8); };
                int color = (fade(p >> 11, 31) << 11) | (fade((p >> 5) & 63, 63) << 5) | fade(p & 31, 31);
                CHECK(dest[(y + cy) * w + x + cx] == color);
            }
        }
    }
    release_warp();
    CHECK(draw(0, 0));
    release_warp();
    std::printf("Metal: RGB565 time warp pixels and resource recreation passed\n");
    return true;
}

bool run()
{
    SDL_SetHint(SDL_HINT_MAC_BACKGROUND_APP,"1");
    ra2::metal::hide_test_window();
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    auto* window = SDL_CreateWindow("RA2 Metal test", 800, 600, SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
    CHECK(window);
    auto* renderer = SDL_CreateRenderer(window, "metal");
    CHECK(renderer && ra2::metal::attach(renderer));
    std::printf("Metal: %s / %s / %s\n", SDL_GetCurrentVideoDriver(),
                SDL_GetRendererName(renderer), ra2::metal::device_name());
    CHECK(batch_test());
    CHECK(particle_and_image_test());
    CHECK(voxel_test());
    CHECK(display(renderer, 800, 600));
    CHECK(ra2::gpu::stats().checked_frames == 0);
    ra2::gpu::set_verify(true);
    CHECK(display(renderer, 799, 599));
    ra2::gpu::set_verify(false);
    CHECK(ra2::gpu::stats().checked_frames == 3);
    CHECK(time_warp());
    ra2::gpu::sync();
    auto counters = ra2::gpu::stats();
    CHECK(counters.direct_frames == 6 && !counters.cpu_frames && !counters.errors);
    std::puts("Metal: all six frames copied to SDL textures on the GPU");
    ra2::metal::detach();
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return true;
}
}
int main() { return run() ? 0 : 1; }
