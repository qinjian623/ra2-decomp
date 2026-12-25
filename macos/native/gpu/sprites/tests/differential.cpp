// SPDX-License-Identifier: GPL-3.0-or-later
// No game files or window are needed. Run the actual staged row blitters as
// the reference, not a second implementation of the shader's formulas.
#include "always.h"
#include "blit.h"
#include "rlerle.h"
#include "bsurface.h"
#include "metal_batch.h"
#include "voxel/raster.h"
#include <cstdio>
#include <cstring>

// The isolated test links the blitters without initializing DirectDraw.
int DSurface::RedRight = 11, DSurface::RedLeft = 3;
int DSurface::GreenRight = 5, DSurface::GreenLeft = 2;
int DSurface::BlueRight = 0, DSurface::BlueLeft = 3;

namespace {
namespace gpu = ra2::gpu;
using Index = unsigned char;
using Pixel = unsigned short;
constexpr int w = 43, h = 17, pitch = 73, rows = 38, n = pitch * rows;
constexpr unsigned family = unsigned(gpu::Family::sprites);
constexpr int shades = 19;
constexpr Pixel half_mask = 0x7bef, quarter_mask = 0x39e7;

struct Fixture {
    Index pixels[w * h]{}, encoded[(2 * w + 2) * h]{};
    Pixel direct[w * h]{};
    signed char offsets[(2 * w + 7) * (h + 2)]{};
    BSurface raw{w, h, 1, pixels}, rle{w, h, 1, encoded}, words{w, h, 2, direct};
    BSurface shape{2 * w + 7, h + 2, 1, offsets};
    BSurface dst{pitch, rows, 2}, dst8{pitch, rows, 1};
    ZBuffer z{dst.Get_Rect()};
    ABuffer a{dst.Get_Rect()};
    int classes = 0, failures = 0;

    Fixture() {
        DepthBuffer = &z;
        AlphaBuffer = &a;
        gpu::sync();
        // Scroll independently so some rows straddle an allocation boundary.
        z.Pan(52, -13, 0xffff);
        a.Pan(47, -10, 127);
        gpu::sync();
        for (unsigned i = 0; i < sizeof(offsets); ++i)
            offsets[i] = int((i * 71u) % 69u) - 34;
        Index* next = encoded;
        for (int y = 0; y < h; ++y) {
            Index* line = next;
            next += 2;
            for (int x = 0; x < w;) {
                if (!x || (x + y * 5) % 7 == 0) {
                    int run = !x ? 5 : 1 + (x * 3 + y) % 6;
                    if (run > w - x) run = w - x;
                    *next++ = 0;
                    *next++ = Index(run);
                    x += run;
                } else {
                    const int i = y * w + x++;
                    *next++ = pixels[i] = Index(1 + (i * 43) % 255);
                    direct[i] = Pixel(i * 433 + 1);
                }
            }
            line[0] = Index(next - line);
            line[1] = Index((next - line) >> 8);
        }
    }

    ~Fixture() { AlphaBuffer = nullptr; DepthBuffer = nullptr; }

    bool wide(const Index** remap, const Index* shadow, const Pixel* palette) {
        constexpr int width = 307;
        Index row[width + 2]{Index((width + 2) & 255), Index((width + 2) >> 8)};
        for (int i = 0; i < width; ++i) row[i + 2] = Index(i % 255 + 1);
        BSurface image(width, 1, 1, row), wide16(width, 1, 2), wide8(width, 1, 1);
        ZBuffer depth(image.Get_Rect());
        DepthBuffer = &depth;
        AlphaBuffer = nullptr;
        const auto before = gpu::stats();
        auto draw = [&](BSurface& target, const RLEBlitter& blitter) {
            std::memset(depth.Get_Surface()->Lock(), 255, width * 2);
            depth.Get_Surface()->Unlock();
            return RLE_Blit(target, target.Get_Rect(), image, image.Get_Rect(), blitter, -4, ZGRAD_GROUND);
        };
        bool ok = draw(wide16, RLEBlitTransZRemapXlatZReadWrite<Pixel>(remap, palette)) &&
                  draw(wide8, RLEBlitTransRemapDestZReadWrite<Index>(shadow));
        DepthBuffer = &z;
        AlphaBuffer = &a;
        auto after = gpu::stats();
        return ok && after.comparisons[family] == before.comparisons[family] + 2 &&
               after.mismatches[family] == before.mismatches[family];
    }

    void reset() {
        auto* colors = static_cast<Pixel*>(dst.Lock());
        auto* indices = static_cast<Index*>(dst8.Lock());
        auto* depth = static_cast<Pixel*>(z.Get_Surface()->Lock());
        auto* light = static_cast<Pixel*>(a.Get_Surface()->Lock());
        for (int i = 0; i < n; ++i) {
            colors[i] = Pixel(i * 1013 + 0x153f);
            indices[i] = Index(i * 11 + 25);
            depth[i] = Pixel(32768 - 37 + (i * 59) % 73);
            light[i] = Pixel((i * 51) % 256);
        }
        dst.Unlock(); dst8.Unlock();
        z.Get_Surface()->Unlock(); a.Get_Surface()->Unlock();
    }

    void run(const char* name, const Blitter& b) { test(name, &b, nullptr); }
    void run(const char* name, const RLEBlitter& b) { test(name, nullptr, &b); }

    void test(const char* name, const Blitter* b, const RLEBlitter* r) {
        ++classes;
        const auto style = b ? b->Sprite_Style(1000) : r->Sprite_Style(1000);
        auto& dest = style.pixel_bytes == 1 ? dst8 : dst;
        auto& src = (style.flags & gpu::sprites::RawPixels) && style.pixel_bytes == 2 ? words : raw;
        for (int i = 0; i < 4; ++i) {
            reset();
            const auto before = gpu::stats();
            const Rect window(6, 5, 56, 27);
            const Rect rect(i & 1 ? -3 : 7, i & 2 ? -1 : 4, w, h);
            const int height = style.flags & gpu::sprites::WriteAlpha ? -32730 : -5;
            const int intensity = style.flags & gpu::sprites::WriteAlpha ? 2 : 1000 + i * 319;
            const Pixel tint = i & 1 ? 0x8110 : 0;
            bool ok = b ? Bit_Blit(dest, window, rect, src, src.Get_Rect(), src.Get_Rect(),
                                   *b, height, ZGradientType(i), intensity, tint, 0)
                        : RLE_Blit(dest, window, rect, rle, rle.Get_Rect(), rle.Get_Rect(),
                                   *r, height, ZGradientType(i), intensity, 0, i & 2 ? &shape : nullptr,
                                   Point2D(1, 1), tint);
            const auto after = gpu::stats();
            if (!ok || after.comparisons[family] != before.comparisons[family] + 1 ||
                after.mismatches[family] != before.mismatches[family] || dest.Is_Locked() ||
                src.Is_Locked() || rle.Is_Locked() || shape.Is_Locked()) {
                std::fprintf(stderr, "sprite test failed %s gradient=%d\n", name, i);
                ++failures;
            }
        }
    }

    bool batch(Pixel* palette) {
        Index voxels[gpu::voxel::area]{};
        for (int y = 0; y < h; ++y)
            std::memcpy(voxels + (y + 2) * gpu::voxel::side + 3, pixels + y * w, w);
        const Rect clipped(-3, -1, w, h), base(9, 3, w, h);
        RLEBlitTransXlatAlphaZReadWrite<Pixel> lit(palette, shades);
        RLEBlitTransDarkenZReadWrite<Pixel> shadow(half_mask);
        BlitTransLucent25<Pixel> translucent(palette, quarter_mask);

        Pixel expected[n], depth[n];
        for (int reference = 1; reference >= 0; --reference) {
            gpu::set_verify(reference);
            reset();
            auto before = gpu::stats();
            auto* cache = gpu::voxel::save(voxels, 3, 2, w, h, 17);
            if (!cache) return false;
            BSurface cached(w, h, 1, cache);
            if (!RLE_Blit(dst, dst.Get_Rect(), clipped, cached, cached.Get_Rect(), cached.Get_Rect(),
                          lit, -4, ZGRAD_90DEG, 1207, 0, nullptr, Point2D(0, 0), 0x8000))
                return false;
            if (!RLE_Blit(dst, base, rle, rle.Get_Rect(), shadow, -11, ZGRAD_GROUND)) return false;
            if (!Bit_Blit(dst, base, raw, raw.Get_Rect(), translucent)) return false;
            // The palette can change in place between draws in the same batch.
            for (int i = 0; i < 256; ++i) palette[i] ^= 0x739b;
            if (!Bit_Blit(dst, clipped, raw, raw.Get_Rect(), translucent)) return false;
            for (int i = 0; i < 256; ++i) palette[i] ^= 0x739b;
            if (!reference && gpu::stats().submits != before.submits) return false;
            auto* colors = dst.Lock();
            auto* values = z.Get_Surface()->Lock();
            bool ok = true;
            if (reference) {
                std::memcpy(expected, colors, sizeof(expected));
                std::memcpy(depth, values, sizeof(depth));
            } else {
                ok = !std::memcmp(expected, colors, sizeof(expected)) &&
                     !std::memcmp(depth, values, sizeof(depth)) && gpu::stats().submits == before.submits + 1;
            }
            dst.Unlock(); z.Get_Surface()->Unlock();
            if (!ok) return false;
        }
        return true;
    }
};

bool run() {
    gpu::set_verify(true);
    Fixture t;
    Pixel table[256 * shades];
    Index map[256], shadow[256];
    for (int i = 0; i < 256 * shades; ++i) table[i] = Pixel(i * 1151 + 0x51e3);
    for (int i = 0; i < 256; ++i) {
        map[i] = Index(i * 7 + 3);
        shadow[i] = Index(i / 2);
    }
    const Index* remap = map;

#define RUN(K, T, ...) t.run(#K, K<T>(__VA_ARGS__))
#define BOTH(K, ...) RUN(Blit##K, Pixel, __VA_ARGS__); RUN(RLEBlit##K, Pixel, __VA_ARGS__)
#define THREE(K, ...) BOTH(K, __VA_ARGS__); BOTH(K##ZRead, __VA_ARGS__); BOTH(K##ZReadWrite, __VA_ARGS__)
    RUN(BlitPlain, Pixel);
    RUN(BlitTrans, Pixel);
    RUN(BlitPlainXlat, Pixel, table);
    RUN(BlitPlainXlatAlpha, Pixel, table, shades);
    RUN(BlitPlainXlatZRead, Pixel, table);
    RUN(BlitPlainXlatZReadWrite, Pixel, table);
    THREE(TransXlat, table);
    THREE(TransXlatAlpha, table, shades);
    RUN(BlitTransXlatWriteAlpha, Pixel);
    RUN(BlitTransXlatMultWriteAlpha, Pixel);
    BOTH(TransRemapXlat, map, table);
    RUN(RLEBlitTransRemapXlatZRead, Pixel, map, table);
    RUN(RLEBlitTransRemapXlatZReadWrite, Pixel, map, table);
    THREE(TransZRemapXlat, &remap, table);
    THREE(TransZRemapXlatAlpha, &remap, table, shades);
    THREE(TransDarken, half_mask);
    RUN(BlitDarken, Pixel, half_mask);
    RUN(BlitTransRemapDest, Index, shadow);
    RUN(RLEBlitTransRemapDest, Index, shadow);
    RUN(RLEBlitTransRemapDestZRead, Index, shadow);
    RUN(RLEBlitTransRemapDestZReadWrite, Index, shadow);
#define LUCENT(K, MASK) THREE(K, table, MASK); BOTH(K##ZReadWarp, table, MASK); \
    THREE(K##Alpha, table, shades, MASK); BOTH(K##AlphaZReadWarp, table, shades, MASK)
    LUCENT(TransLucent25, quarter_mask);
    LUCENT(TransLucent50, half_mask);
    LUCENT(TransLucent75, quarter_mask);
    RUN(BlitTranslucent50NonzeroAlpha, Pixel, table, half_mask);
    RUN(BlitTranslucent50ZeroAlpha, Pixel, table, half_mask);
    RUN(BlitTranslucent75NonzeroAlpha, Pixel, table, quarter_mask);
    RUN(BlitTranslucent75ZeroAlpha, Pixel, table, quarter_mask);
    RUN(BlitTranslucentWriteAlpha, Pixel, table);
#undef LUCENT
#undef THREE
#undef BOTH
#undef RUN

    std::printf("Sprite tests: %d classes, %d failures\n", t.classes, t.failures);
    if (t.classes != 100 || t.failures || !t.wide(&remap, shadow, table) || !t.batch(table)) return false;
    gpu::sync();
    const auto stats = gpu::stats();
    return !stats.errors && !stats.mismatches[family] && !stats.fallbacks[family] &&
           stats.comparisons[family] == 406 && stats.calls[family] == 410;
}
} // namespace

int main() {
    if (!gpu::start()) return 77;
    const bool ok = run();
    gpu::report();
    gpu::stop();
    return ok ? 0 : 1;
}
