// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"
#include "preview_gpu.h"
#include "dsurface.h"
#include "lzopipe.h"
#include "lzostraw.h"
#include <climits>
#include <cstdlib>
#include <cstring>

namespace ra2::gpu::preview {
namespace {

enum Mode : int { Decode, Encode, Unpack, Count, Index, Cells, DecodePCX, EncodePCX };
struct Params {
    int mode, width, pitch, count;
    int rl, rr, gl, gr, bl, br;
    unsigned half_mask, quarter_mask, gray;
};
static_assert(sizeof(Params) == 13 * 4);

constexpr char shader[] = R"metal(
#include <metal_stdlib>
using namespace metal;

enum Mode : int { Decode, Encode, Unpack, Count, Index, Cells, DecodePCX, EncodePCX };
struct Params {
    int mode, width, pitch, count;
    int rl, rr, gl, gr, bl, br;
    uint half_mask, quarter_mask, gray;
};

inline ushort pack_preview(int3 rgb, constant Params& p) {
    return ushort(((rgb.r >> p.rl) << p.rr) | ((rgb.g >> p.gl) << p.gr) | ((rgb.b >> p.bl) << p.br));
}

inline int3 unpack_preview(ushort raw, constant Params& p) {
    return int3((raw >> p.rr) << p.rl, (raw >> p.gr) << p.gl, (raw >> p.br) << p.bl) & 255;
}

inline int3 palette_rgb(ushort key) {
    return int3((key >> 4) & 240, key & 240, (key & 15) << 4);
}

inline uint blend_preview(uint src, uint dst, int level, constant Params& p) {
    // DSurface::Blend_Pixel treats 25 and 75 alike.
    if (level == 50) return ((src >> 1) & p.half_mask) + ((dst >> 1) & p.half_mask);
    if (level == 25 || level == 75) return ((src >> 2) & p.quarter_mask) << 2;
    return level == 0 ? dst : src;
}

kernel void ra2_preview_image(
    constant Params& p [[buffer(0)]], constant uint* off [[buffer(1)]],
    device ushort* image [[buffer(2)]], device uchar* bytes [[buffer(3)]],
    device const ushort* palette [[buffer(4)]], device atomic_uint* counts [[buffer(5)]],
    device const uint4* cells [[buffer(6)]], uint2 xy [[thread_position_in_grid]])
{
    uint i = xy.y * p.width + xy.x;
    uint pixel = off[0] / 2 + xy.y * p.pitch + xy.x;
    bytes += off[1];
    palette += off[2] / 2;
    if (p.mode == Decode || p.mode == Encode || p.mode == DecodePCX || p.mode == EncodePCX) {
        if (p.mode == Decode && i >= uint(p.count)) return;
        bool pcx = p.mode == DecodePCX || p.mode == EncodePCX;
        uint step = pcx ? uint(p.count) : 1;
        uint r = pcx ? xy.y * 3 * step + xy.x : i * 3;
        if (p.mode == Decode || p.mode == DecodePCX) {
            image[pixel] = pack_preview(int3(bytes[r], bytes[r + step], bytes[r + 2 * step]), p);
        } else {
            int3 rgb = unpack_preview(image[pixel], p);
            bytes[r] = uchar(rgb.r);
            bytes[r + step] = uchar(rgb.g);
            bytes[r + 2 * step] = uchar(rgb.b);
        }
    } else if (p.mode == Unpack) {
        uint k = bytes[i];
        image[pixel] = k < uint(p.count) ? pack_preview(palette_rgb(palette[k]), p) : 0;
    } else if (p.mode == Count) {
        int3 c = unpack_preview(image[pixel], p) & 240;
        image[pixel] = pack_preview(c, p);
        uint key = (c.r << 4) | c.g | (c.b >> 4);
        atomic_fetch_add_explicit(counts + off[3] / 4 + key, 1u, memory_order_relaxed);
    } else if (p.mode == Index) {
        int3 c = unpack_preview(image[pixel], p);
        uint best = 65535, which = 0;
        for (int k = 0; k < p.count; ++k) {
            int3 diff = abs(palette_rgb(palette[k]) - c);
            uint d = diff.r + diff.g + diff.b;
            if (d < best) {
                which = uint(k);
                best = d;
                if (!d) break;
            }
        }
        bytes[i] = uchar(which);
    } else {
        uint4 cell = cells[off[4] / 16 + i];
        int level = int(cell.z);
        if (level < 0) return;
        uint pair = cell.x, radar = cell.y;
        // The ore overlay is first blended into a 16-bit value, then
        // applied to each half of the pair. Its top half is now zero.
        if (cell.w) pair = blend_preview(radar, pair & 65535, level, p);
        uint left = blend_preview(radar, pair >> 16, level, p);
        uint right = blend_preview(radar, pair & 65535, level, p);
        if (!left || !right) left = right = p.gray;
        image[pixel + xy.x] = ushort(left);
        image[pixel + xy.x + 1] = ushort(right);
    }
}
)metal";

bool suitable(Surface& s)
{
    return active() && s.Bytes_Per_Pixel() == 2 && s.Get_Width() > 0 && s.Get_Height() > 0 &&
           s.Get_Width() <= INT_MAX / 3 / s.Get_Height();
}

struct Image {
    Surface& s;
    unsigned short* data;
    int width, height, pitch;

    explicit Image(Surface& source) : s(source), width(s.Get_Width()), height(s.Get_Height()) {
        DrawLock lock;
        data = static_cast<unsigned short*>(s.Lock());
        pitch = s.Stride() / 2;
    }
    ~Image() { if (data) s.Unlock(); }
    explicit operator bool() const { return data && pitch >= width; }
    unsigned short& operator[](int i) { return data[(i / width) * pitch + i % width]; }

    bool run(Mode mode, int count, Arg bytes = {}, Arg palette = {}, Arg counts = {}, Arg cells = {}) {
        Params p{mode, mode == Cells ? width / 2 : width, pitch, count,
                 DSurface::RedLeft, DSurface::RedRight, DSurface::GreenLeft, DSurface::GreenRight,
                 DSurface::BlueLeft, DSurface::BlueRight, DSurface::Get_Halfbright_Mask(),
                 DSurface::Get_Quarterbright_Mask(), unsigned(DSurface::Build_Hicolor_Pixel(128, 128, 128))};
        auto access = mode == Encode || mode == EncodePCX || mode == Index
                        ? Access::read : Access::read_write;
        auto n = (std::size_t(height - 1) * pitch + width) * 2;
        if (!dispatch(Family::radar, shader, "ra2_preview_image", p.width, height, &p, sizeof(p),
                      {{data, n, access}, bytes, palette, counts, cells})) {
            fallback(Family::radar);
            return false;
        }
        return !verifying();
    }
};

template<class T>
struct Readback {
    T* data;
    std::size_t bytes;
    explicit Readback(std::size_t count) : data(static_cast<T*>(allocate(count * sizeof(T)))),
                                           bytes(count * sizeof(T)) {}
    ~Readback() { release(data); }
    Arg output() { return {data, bytes, Access::read_write}; }
};

RGBClass expand(unsigned short color)
{
    return RGBClass((color >> 4) & 0xf0, color & 0xf0, (color & 15) << 4);
}

} // namespace

bool read_rgb(Surface& s, LZOStraw& stream, bool& complete)
{
    if (!suitable(s)) return false;
    Image out(s);
    if (!out) return false;
    const int length = out.width * out.height * 3;
    std::vector<unsigned char> rgb(length);
    const int got = stream.Get(rgb.data(), length);
    complete = got == length;
    // A short PreviewPack leaves complete triples visible, then returns false.
    if (got < 3) return true;
    Verify verify;
    if (!out.run(Decode, got / 3, {rgb.data(), std::size_t(got)}))
        for (int i = 0; i < got / 3; ++i)
            out[i] = DSurface::Build_Hicolor_Pixel(rgb[3*i], rgb[3*i+1], rgb[3*i+2]);
    return true;
}

bool write_rgb(Surface& s, LZOPipe& pipe, int& total)
{
    static_assert(sizeof(RGBClass) == 3);
    if (!suitable(s)) return false;
    Image in(s);
    if (!in) return false;
    const int n = in.width * in.height;
    Readback<unsigned char> rgb(3 * n);
    if (!rgb.data) { fallback(Family::radar); return false; }
    {
        Verify verify;
        if (!in.run(Encode, n, rgb.output()))
            for (int i = 0; i < n; ++i) {
                auto color = DSurface::Deconstruct_Hicolor_Pixel(in[i]);
                std::memcpy(rgb.data + i * 3, &color, 3);
            }
    }
    touch(rgb.data);
    total += pipe.Put(rgb.data, int(rgb.bytes));
    return true;
}

bool read_indexed(Surface& s, const unsigned short* palette, int colors, const unsigned char* indices)
{
    if (!suitable(s) || colors <= 0 || colors > 256) return false;
    Image out(s);
    if (!out) return false;
    Verify verify;
    const int n = out.width * out.height;
    if (!out.run(Unpack, colors, {indices, std::size_t(n)}, {palette, 2ull * colors}))
        for (int i = 0; i < n; ++i)
            out[i] = indices[i] < colors ? DSurface::Build_Hicolor_Pixel(expand(palette[indices[i]])) : 0;
    return true;
}

bool histogram(Surface& s, int* counts)
{
    if (!suitable(s)) return false;
    Image pixels(s);
    if (!pixels) return false;
    Readback<int> bins(4096);
    if (!bins.data) { fallback(Family::radar); return false; }
    std::memset(bins.data, 0, bins.bytes);
    {
        Verify verify;
        if (!pixels.run(Count, 0, {}, {}, bins.output()))
            for (int i = 0; i < pixels.width * pixels.height; ++i) {
                auto rgb = DSurface::Deconstruct_Hicolor_Pixel(pixels[i]);
                int r = rgb.Get_Red() & 240, g = rgb.Get_Green() & 240, b = rgb.Get_Blue() & 240;
                pixels[i] = DSurface::Build_Hicolor_Pixel(r, g, b);
                ++bins.data[(r << 4) | g | (b >> 4)];
            }
    }
    touch(bins.data);
    std::memcpy(counts, bins.data, bins.bytes);
    return true;
}

bool nearest(Surface& s, const unsigned short* palette, int colors, unsigned char* indices)
{
    if (!suitable(s) || colors <= 0 || colors > 256) return false;
    Image pixels(s);
    if (!pixels) return false;
    Readback<unsigned char> result(pixels.width * pixels.height);
    if (!result.data) { fallback(Family::radar); return false; }
    {
        Verify verify;
        if (!pixels.run(Index, colors, result.output(), {palette, 2ull * colors}))
            for (int i = 0; i < pixels.width * pixels.height; ++i) {
                auto c = DSurface::Deconstruct_Hicolor_Pixel(pixels[i]);
                int distance = 65535;
                for (int k = 0; k < colors; ++k) {
                    auto other = expand(palette[k]);
                    int d = std::abs(c.Get_Red() - other.Get_Red()) + std::abs(c.Get_Green() - other.Get_Green())
                          + std::abs(c.Get_Blue() - other.Get_Blue());
                    if (d < distance) {
                        distance = d;
                        result.data[i] = k;
                        if (d == 0) break;
                    }
                }
            }
    }
    touch(result.data);
    std::memcpy(indices, result.data, result.bytes);
    return true;
}

Planes::Planes(Surface& s, int plane_width) : surface(s), pitch(plane_width)
{
    if (suitable(s) && pitch >= s.Get_Width() && pitch <= INT_MAX / 3 / s.Get_Height())
        data = static_cast<unsigned char*>(allocate(3ull * pitch * s.Get_Height()));
}

Planes::~Planes()
{
    release(data);
}

void Planes::to_surface()
{
    Image out(surface);
    if (!out || !data) return;
    Verify verify;
    if (!out.run(DecodePCX, pitch, {data, 3ull * pitch * out.height})) {
        for (int y = 0; y < out.height; ++y) {
            const auto* line = row(y);
            for (int x = 0; x < out.width; ++x)
                out.data[y * out.pitch + x] = DSurface::Build_Hicolor_Pixel(
                    line[x], line[x + pitch], line[x + 2 * pitch]);
        }
    }
}

bool Planes::from_surface()
{
    if (!data) return false;
    Image in(surface);
    if (!in) return false;
    {
        Verify verify;
        if (!in.run(EncodePCX, pitch, {data, 3ull * pitch * in.height, Access::read_write})) {
            for (int y = 0; y < in.height; ++y) {
                auto* line = row(y);
                for (int x = 0; x < in.width; ++x) {
                    auto c = DSurface::Deconstruct_Hicolor_Pixel(in.data[y * in.pitch + x]);
                    line[x] = c.Get_Red();
                    line[x + pitch] = c.Get_Green();
                    line[x + 2 * pitch] = c.Get_Blue();
                }
            }
        }
    }
    touch(data);
    return true;
}

Grid::Grid(Surface& s) : surface(s)
{
    if (suitable(s) && !(s.Get_Width() & 1)) cells.resize(s.Get_Width() / 2 * s.Get_Height());
}

void Grid::add(int x, int y, unsigned pair, unsigned radar, int level, bool ore)
{
    if (x >= 0 && y >= 0 && x < surface.Get_Width() && y < surface.Get_Height())
        cells[y * (surface.Get_Width() / 2) + x / 2] = {pair, radar, level, ore};
}

void Grid::draw()
{
    if (cells.empty()) return;
    static_assert(sizeof(Sample) == 16);
    Image out(surface);
    if (!out) return;
    Verify verify;
    if (!out.run(Cells, 0, {}, {}, {}, {cells.data(), cells.size() * sizeof(Sample)})) {
        for (std::size_t i = 0; i < cells.size(); ++i) {
            auto c = cells[i];
            if (c.level < 0) continue;
            if (c.ore) c.pair = DSurface::Blend_Pixel(c.radar, c.pair, c.level);
            int left = DSurface::Blend_Pixel(c.radar, c.pair >> 16, c.level);
            int right = DSurface::Blend_Pixel(c.radar, c.pair, c.level);
            if (!left || !right) left = right = DSurface::Build_Hicolor_Pixel(128, 128, 128);
            out[2*i] = left;
            out[2*i+1] = right;
        }
    }
}

} // namespace ra2::gpu::preview
