// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the installed game's VXL loader and render queue with synthetic
// geometry. The same data goes through the original CPU functions and Metal.
#include "always.h"
#include "rect.h"
#include "bsurface.h"
#include "ramfile.h"
#include "stbuffer.h"
#include "voxlib.h"
#include "surface_ops.h"
#include "voxel/engine.h"
#include "voxel/voxel.h"
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
using Byte = unsigned char;
using Bytes = std::vector<Byte>;
namespace gpu = ra2::gpu;
namespace vxl = ra2::gpu::voxel;
constexpr unsigned family = unsigned(gpu::Family::voxel);
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "VXL line %d: %s failed\n", __LINE__, #expr); return false; \
} } while (false)

void append(Bytes& file, const void* data, std::size_t bytes)
{
    const auto* src = static_cast<const Byte*>(data);
    file.insert(file.end(), src, src + bytes);
}

Bytes fixture(bool normals, bool tall = false)
{
    VoxelLayerInfoStruct l{};
    l.XSize = 23;
    l.YSize = 15;
    l.ZSize = tall ? 172 : 11;
    l.NormalType = normals ? 4 : 0;
    l.Scale = 1;
    l.MinBounds = Vector3(-11.5f, -7.5f, -5.5f);
    l.MaxBounds = Vector3(11.5f, 7.5f, 5.5f);
    l.Transform[0] = l.Transform[5] = l.Transform[10] = 1;
    constexpr int columns = 23*15;
    l.StartOffset = 1;
    l.EndOffset = l.StartOffset + 4*columns;
    l.DataOffset = l.EndOffset + 4*columns;
    Bytes data(l.DataOffset, 0xff);
    for (int i = 0; i < columns; ++i) {
        if (i % 5 == 1) continue;
        unsigned start = unsigned(data.size()) - l.DataOffset;
        auto run = [&](int skip, int count) {
            data.push_back(Byte(skip));
            data.push_back(Byte(count));
            for (int k = 0; k < count; ++k) {
                data.push_back(Byte(i*13 + k*91));
                if (normals) data.push_back(Byte((i*11 + k*3) % 245));
            }
            data.push_back(Byte(count));
        };
        run(i % 3, 3);
        run(2, 4 - i % 3);
        run(2, 0);
        if (tall) run(160, 1);
        unsigned end = unsigned(data.size()) - l.DataOffset - 1;
        std::memcpy(data.data()+l.StartOffset+4*i, &start, 4);
        std::memcpy(data.data()+l.EndOffset+4*i, &end, 4);
    }
    VoxelHeaderStruct header{};
    std::memcpy(header.Name, VOXEL_ANIM_ID, sizeof(VOXEL_ANIM_ID));
    header.LayerCount = 2;
    header.LayerInfoCount = 1;
    header.DataSize = int(data.size());
    VoxelLayerHeaderStruct layers[2]{};
    Bytes file;
    append(file, &header, sizeof(header));
    append(file, layers, sizeof(layers));
    append(file, data.data(), data.size());
    append(file, &l, sizeof(l));
    return file;
}

bool compare(bool normals, bool tall = false)
{
    Bytes file = fixture(normals, tall);
    RAMFileClass input(file.data(), int(file.size()));
    VoxelLibrary model(input);
    CHECK(!model.Load_Failed() && gpu::managed(model.Get_Layer_Info(0, 0).StartOffset));
    for (unsigned i = 0; i < 256; ++i) {
        VoxelNormalTranslateTable[i] = (11*i+3) % 32;
        for (unsigned row = 0; row < 32; ++row)
            VoxelPaletteTranslateTable[row][i] = Byte(row*13 + i*9);
    }
    StaticBufferClass cache(4096);
    const auto before = gpu::stats();
    const int poses = tall ? 32 : 512;
    for (int i = 0; i < poses; ++i) {
        // The signs of the camera's depth row select all eight anchors.
        // The X/Y steps exercise fixed-point carries as well as collisions.
        const auto step = [](int k) { return ((k*53 % 181) - 90) / 100.0f; };
        Matrix3D m(step(i), step(i+2), step(i+5), 0,
                   step(i+11), step(i+23), step(i+41), 0,
                   i&1 ? 0.36f : -0.36f, i&2 ? 0.61f : -0.61f, i&4 ? 0.54f : -0.54f, 0);
        VoxelDrawSystem::EnableLighting = (i & 8) != 0;
        VoxelDrawSystem::EnableZBuffer = (i & 16) != 0;
        VoxelDrawSystem::Reset();
        VoxelDrawSystem::Prep_For_Object(&model, 0, 0, m);
        m[0].W += 1.5f;
        m[2].W += (i&32) ? -1.5f : 2.0f;
        VoxelDrawSystem::Prep_For_Object(&model, 1, 0, m);
        auto region = VoxelDrawSystem::Render();
        CHECK(region.Bounds.Width > 0 && region.Bounds.Height > 0);
        if (i == 0 || i == poses-1) {
            auto* entry = cache.Add(*VoxelDrawSystem::Get_Surface(), region);
            CHECK(entry && vxl::cached(entry->Data));
            for (int line = 0; line < region.Bounds.Height; ++line)
                CHECK(!std::memcmp(entry->Data + line*entry->Width,
                                   VoxelColorTarget + (region.Bounds.Y+line)*256 + region.Bounds.X,
                                   entry->Width));
        }
        if (gpu::stats().mismatches[family]) {
            std::fprintf(stderr, "VXL normals=%d transform=%d\n", normals, i);
            return false;
        }
    }
    Matrix3D camera(true);
    Matrix3D motion(true);
    for (int bpp = 0; bpp <= 2; ++bpp) {
        Bytes pixels(256*256*2);
        for (unsigned i = 0; i < pixels.size(); i += 11) pixels[i] = 64;
        BSurface mask(256, 256, bpp ? bpp : 1, pixels.data());
        VoxelDrawSystem::Reset();
        VoxelDrawSystem::Prep_For_Shadow(&model, 0, 0, camera, motion, Vector3(0,0,0),
                                        bpp ? &mask : nullptr);
        Rect rect;
        int x, y;
        VoxelDrawSystem::Render(rect, x, y);
        CHECK(rect.Width > 0 && rect.Height > 0);
    }
    const auto after = gpu::stats();
    // Each pose resets the previous rectangle and projects two layers.
    CHECK(after.comparisons[family] - before.comparisons[family] == poses*3 + 2 + 3*2);
    CHECK(!after.mismatches[family] && !after.fallbacks[family] && !after.errors);
    return true;
}

bool queued()
{
    Bytes data = fixture(true);
    RAMFileClass input(data.data(), int(data.size()));
    VoxelLibrary model(input);
    CHECK(!model.Load_Failed());
    Matrix3D pose(true);
    pose[1].Z = -0.56f;
    pose[2].Y = 0.44f;
    VoxelDrawSystem::EnableLighting = true;
    VoxelDrawSystem::EnableZBuffer = true;
    auto draw = [&] {
        VoxelDrawSystem::Reset();
        VoxelDrawSystem::Prep_For_Object(&model, 0, 0, pose);
        return VoxelDrawSystem::Render();
    };
    VoxelDrawSystem::Clear_Buffer();
    VoxelDrawSystem::Clear_Z_Buffer();
    {
        gpu::Reference cpu;
        draw();
    }
    const Bytes color(VoxelColorTarget, VoxelColorTarget + vxl::area);
    const Bytes depth(VoxelDepthTarget, VoxelDepthTarget + vxl::area);
    VoxelDrawSystem::Clear_Buffer();
    VoxelDrawSystem::Clear_Z_Buffer();
    const auto before = gpu::stats();
    auto region = draw();
    StaticBufferClass cache(4096);
    auto* entry = cache.Add(*VoxelDrawSystem::Get_Surface(), region);
    CHECK(entry && vxl::cached(entry->Data));
    auto* base = entry->Data;
    cache.Reset();
    entry = cache.Add(*VoxelDrawSystem::Get_Surface(), region);
    CHECK(entry && entry->Data == base);
    // Metal retains the input until this command has completed.
    model.Clear();
    CHECK(gpu::stats().submits == before.submits);
    const Bytes zeros(vxl::area);
    CHECK(!std::memcmp(VoxelColorTarget, zeros.data(), vxl::area));
    CHECK(!std::memcmp(VoxelDepthTarget, zeros.data(), vxl::area));
    gpu::sync();
    CHECK(color != zeros && depth != zeros);
    CHECK(!std::memcmp(VoxelColorTarget, color.data(), vxl::area));
    CHECK(!std::memcmp(VoxelDepthTarget, depth.data(), vxl::area));
    CHECK(gpu::stats().submits == before.submits+1);
    return true;
}
} // namespace

int main()
{
    if (!ra2::gpu::start() || !ra2::gpu::active()) return 1;
    ra2::gpu::set_verify(true);
    bool ok = compare(false) && compare(true) && compare(false, true);
    ra2::gpu::set_verify(false);
    if (ok) ok = queued();
    ra2::gpu::report();
    ra2::gpu::stop();
    if (!ok) return 1;
    std::puts("Metal VXL: 1056 two-layer poses, nine shadows and six indexed cache writes matched CPU");
    return 0;
}
