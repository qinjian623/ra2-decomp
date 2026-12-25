// SPDX-License-Identifier: GPL-3.0-or-later
#include "kernels.h"
#include "metal_batch.h"
#include "raster.h"
#include "voxel.h"
#include <algorithm>
#include <cstring>

namespace ra2::gpu::voxel {
namespace {
static_assert(sizeof(Layer) == 29 * 4);
constexpr auto family = Family::voxel;
constexpr unsigned ranks_bytes = area * sizeof(unsigned);

struct Storage {
    Byte* cache = nullptr;
    void* ranks = nullptr;
    ~Storage() {
        release(cache);
        release(ranks);
    }
};
Storage storage;

struct Range {
    int first, last;
    bool wraps() const { return first < 0 || last >= 65536; }
    unsigned begin() const { return wraps() ? 0u : unsigned(first) >> 8; }
    unsigned end() const { return wraps() ? side : (unsigned(last) >> 8) + 1; }
    unsigned count() const { return end() - begin(); }
};

Range bounds(const unsigned (&coord)[4], const Layer& l)
{
    Range result{int(coord[0]), int(coord[0])};
    const int counts[] = {int(l.nx)-1, int(l.ny)-1, int(l.nz)-1};
    for (int i = 0; i < 3; ++i) {
        const int delta = counts[i] * std::int16_t(coord[i+1]);
        result.first += std::min(0, delta);
        result.last += std::max(0, delta);
    }
    return result;
}

struct RectParams {
    unsigned x, y, pitch, clear_depth;
};

bool valid_rect(unsigned x, unsigned y, unsigned w, unsigned h)
{
    return x < side && y < side && w && w <= side-x && h && h <= side-y;
}
}

bool clear(Target t, unsigned x, unsigned y, unsigned w, unsigned h, bool z)
{
    if (!valid_rect(x, y, w, h)) return false;
    RectParams p{x, y, 0, z};
    return dispatch(family, kernels, "vxl_clear", w, h, &p, sizeof(p),
                    {{t.color, area, Access::write}, {z ? t.depth : nullptr, z ? area : 0, Access::write}});
}

bool render(Target t, Layer l, const Input& input)
{
    if (!active() || !l.nx || !l.ny || !l.nz || l.nx > 255 || l.ny > 255 || l.nz > 255 ||
        !input.data || l.spans > input.size || l.offsets > input.size ||
        4*l.nx*l.ny > input.size-l.offsets) return false;

    // The loader checks every span before admitting the layer. The bounds
    // below cover the full transform, including transparent columns.
    Range x = bounds(l.x, l);
    Range y = bounds(l.y, l);
    const bool lit = (l.flags & 12u) == 4u;
    const Arg model{input.data, input.size};
    const Arg palette{lit ? input.palette : nullptr, lit ? 8192u : 0u};
    const Arg normals{lit ? input.normals : nullptr, lit ? 256u : 0u};
    const Arg color{t.color, area, Access::read_write};
    if (l.flags & 2u) {
        // The game reserves a border around the render box. Keep a serial
        // GPU path for a wrapped 8.8 transform outside the normal box.
        if (x.end() == side || y.wraps()) l.left = side;
        l.top = y.begin();
        return dispatch(family, kernels, "vxl_depth", l.left == side ? 1 : y.count(), 1,
                        &l, sizeof(l), {model, palette, normals, color, {t.depth, area, Access::read_write}});
    }
    if (input.deltas) {
        // A retained skip delta may be outside this layer's affine bounds.
        l.flags |= 32u;
        x = y = {0, 65535};
    } else if (l.flags == shadow) {
        x.last += 256;
        if (x.last >= 65536 || x.first < 0) y.last += 256;
    } else {
        // At most one X carry per packed increment. Delta skips consume
        // at least one voxel and can't generate any additional carries.
        y.last += int(l.nx+l.ny+l.nz)-3;
    }

    if (!storage.ranks) storage.ranks = allocate(ranks_bytes);
    if (!storage.ranks) return false;
    const Arg ranks{storage.ranks, ranks_bytes, Access::scratch};
    l.left = x.begin();
    l.top = y.begin();
    const Arg mask{input.mask, std::size_t(l.mask_stride)*l.mask_h};
    const Arg deltas{input.deltas, input.deltas ? 1024u : 0u};
    if (!dispatch(family, kernels, "vxl_project", l.nx, l.ny, &l, sizeof(l),
                  {model, palette, normals, mask, ranks, deltas})) return false;
    if (dispatch(family, kernels, "vxl_resolve", x.count(), y.count(), &l, sizeof(l),
                 {ranks, color})) return true;

    // A failed resolve must not leave old ranks for the next layer.
    release(storage.ranks);
    storage.ranks = nullptr;
    return false;
}

Byte* save(const Byte* color, unsigned x, unsigned y, unsigned w, unsigned h, unsigned offset)
{
    if (!active() || !valid_rect(x, y, w, h) || offset > cache_size-w*h) return nullptr;
    if (!storage.cache) storage.cache = static_cast<Byte*>(allocate(cache_size));
    if (!storage.cache) return nullptr;
    auto* result = storage.cache + offset;
    RectParams p{x, y, w, 0};
    Verify check;
    if (!dispatch(family, kernels, "vxl_cache", w, h, &p, sizeof(p),
                  {{color, area}, {result, w*h, Access::write}})) return nullptr;
    if (verifying())
        for (unsigned row = 0; row < h; ++row)
            std::memcpy(result+row*w, color+x+(row+y)*side, w);
    return result;
}

bool cached(const void* pixels)
{
    return storage.cache && reinterpret_cast<std::uintptr_t>(pixels) -
           reinterpret_cast<std::uintptr_t>(storage.cache) < cache_size;
}

Rows::Rows(void*& pixels, int width, int height)
{
    if (!cached(pixels) || width <= 0 || height <= 0 || width > int(side) || height > int(side)) return;
    // The caller synchronizes before falling back. Do not use the legacy
    // compressor here: its lookahead reads one byte beyond a zero tail.
    data_ = new Byte[(2*width+2)*height];
    auto* src = static_cast<const Byte*>(pixels);
    auto* dst = data_;
    for (int row = 0; row < height; ++row, src += width) {
        auto* start = dst;
        dst += 2;
        for (int x = 0; x < width;) {
            Byte value = src[x++];
            *dst++ = value;
            if (!value) {
                int first = x-1;
                while (x < width && x-first < 255 && !src[x]) ++x;
                *dst++ = Byte(x-first);
            }
        }
        start[0] = Byte(dst-start);
        start[1] = Byte((dst-start)>>8);
    }
    pixels = data_;
}
Rows::~Rows() { delete[] data_; }
} // namespace ra2::gpu::voxel
