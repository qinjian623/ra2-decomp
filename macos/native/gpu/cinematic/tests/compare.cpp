// SPDX-License-Identifier: GPL-3.0-or-later
// Test presentation with synthetic pixels only. No codec, media, or sound.
#include "always.h"
#include "rect.h"
#include "bsurface.h"
#include "dsurface.h"
#include "movies.h"
#include "movie_fit.h"
#include <cstdio>
#include <cstring>
#include <vector>

extern bool GameInFocus;
namespace {
namespace gpu = ra2::gpu;
constexpr unsigned family = unsigned(gpu::Family::cinematic);
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "Frame line %d: %s failed\n", __LINE__, #expr); return false; \
} } while (false)

void palette(unsigned char* rgb, int phase)
{
    for (int i = 0; i < 768; ++i) rgb[i] = (i*71+phase) & 255;
}

bool compare()
{
    DSurface target(311, 183, true);
    CHECK(target.Bytes_Per_Pixel() == 2);
    gpu::set_verify(true);
    unsigned char rgb[768];
    const auto before = gpu::stats();
    for (int bpp : {1, 2}) {
        VQHandle handle;
        handle.BufferedFrame = new BSurface(323, 177, bpp);
        handle.DrawSurface = &target;
        auto* data = static_cast<unsigned char*>(handle.BufferedFrame->Lock());
        CHECK(data);
        for (int i = 0; i < 323*177*bpp; ++i) data[i] = (i*61 + i/7) & 255;
        handle.BufferedFrame->Unlock();
        for (int i = 0; i < 32; ++i) {
            handle.InitialRect = Rect((i*37 % 61)-21, (i*19 % 63)-30, 71+13*i, 57+8*i);
            palette(rgb, i*37);
            handle.Draw_Buffered_Frame(reinterpret_cast<const char*>(rgb));
        }
    }

    // BinkCopyToBuffer uses this exact shared RGB565 helper and can pass a
    // clipped viewport, padded rows, and an unaligned host source or output.
    constexpr int pitch = 241, stride = 515;
    auto* dst = static_cast<unsigned char*>(gpu::allocate(pitch*104+3));
    CHECK(dst);
    std::vector<unsigned char> host(stride*185+1);
    for (unsigned i = 0; i < host.size(); ++i) host[i] = (i*53 + i/257) & 255;
    for (int i = 0; i < 32; ++i) {
        ra2::movie::copy_frame(dst+3, pitch, i == 0 ? 257 : 180+i, 140+i,
                              host.data()+1, stride, 257, 185, {i, i/2, 119, 104});
        host[i*53+1] ^= 15;
    }
    gpu::release(dst);
    gpu::set_verify(false);
    auto after = gpu::stats();
    CHECK(after.comparisons[family]-before.comparisons[family] == 96);
    CHECK(!after.fallbacks[family] && !after.errors && !after.mismatches[family]);

    // Queue two frames with different contents at the very same palette
    // address. An upload that assumes pointer identity would lose one row.
    VQHandle handle;
    handle.DrawSurface = &target;
    handle.BufferedFrame = new BSurface(256, 1, 1);
    auto* indices = static_cast<unsigned char*>(handle.BufferedFrame->Lock());
    CHECK(indices);
    for (int i = 0; i < 256; ++i) indices[i] = i;
    handle.BufferedFrame->Unlock();
    for (int row = 0; row < 2; ++row) {
        handle.InitialRect = Rect(0, row, 256, 1);
        palette(rgb, 73*row);
        handle.Draw_Buffered_Frame(reinterpret_cast<const char*>(rgb));
    }
    std::memset(rgb, 0, sizeof(rgb));
    CHECK(gpu::stats().submits == after.submits);
    const auto* pixels = static_cast<unsigned char*>(target.Lock());
    CHECK(pixels);
    for (int row = 0; row < 2; ++row) {
        palette(rgb, 73*row);
        for (int x = 0; x < 256; ++x) {
            const auto* c = rgb+3*x;
            unsigned short expected = DSurface::Build_Hicolor_Pixel(c[0], c[1], c[2]);
            CHECK(!std::memcmp(pixels+row*target.Stride()+2*x, &expected, 2));
        }
    }
    target.Unlock();
    CHECK(gpu::stats().submits == after.submits+1);
    return true;
}
} // namespace

int main()
{
    GameInFocus = true;
    if (!ra2::gpu::start() || !ra2::gpu::active() || DirectDrawCreate(nullptr, &DirectDrawObject, nullptr) != DD_OK ||
        DirectDrawObject->SetDisplayMode(800, 600, 16) != DD_OK) return 1;
    DSurface::RedLeft = DSurface::BlueLeft = 3;
    DSurface::GreenLeft = 2;
    DSurface::RedRight = 11;
    DSurface::GreenRight = 5;
    DSurface::BlueRight = 0;
    bool ok = compare();
    ra2::gpu::report();
    DirectDrawObject->Release();
    DirectDrawObject = nullptr;
    ra2::gpu::stop();
    if (!ok) return 1;
    std::puts("Metal frame presentation: 96 palette and clipped RGB565 draws matched CPU, queued palette changes OK");
    return 0;
}
