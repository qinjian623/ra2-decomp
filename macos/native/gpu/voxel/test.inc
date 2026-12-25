// SPDX-License-Identifier: GPL-3.0-or-later
bool voxel_test()
{
    namespace vxl = ra2::gpu::voxel;
    using namespace ra2::gpu;
    using Byte = unsigned char;
    vxl::Target t{static_cast<Byte*>(allocate(vxl::area)), static_cast<Byte*>(allocate(vxl::area))};
    CHECK(t.color && t.depth);
    const auto before = stats();
    // Two columns with unaligned tables. The second is visited first.
    Byte model[] = {0xff, 0,0,0,0, 5,0,0,0, 4,0,0,0, 9,0,0,0,
                    0,1,52,3,1, 0,1,41,4,1};
    Byte normals[256]{}, palette[8192]{};
    normals[3] = 7;
    palette[7*256+52] = 77;
    vxl::Input input{model, sizeof(model), palette, normals, nullptr};
    vxl::Layer l{};
    l.start = 1;
    l.step_x = -1;
    l.nx = 2;
    l.ny = l.nz = 1;
    l.flags = 5;
    l.offsets = 9;
    l.spans = 17;
    l.x[0] = 11*256;
    l.y[0] = 20*256;
    CHECK(vxl::clear(t, 0, 0, 256, 256, true));
    CHECK(vxl::render(t, l, input));
    auto* lit = vxl::save(t.color, 11, 20, 1, 1, 1);
    CHECK(lit && vxl::cached(lit));

    // The lower-Z voxel at x=10 overwrites its higher-Z neighbor at x=11.
    l.flags = 2;
    l.offsets = 1;
    l.x[1] = 65536-256;
    l.z[0] = 50*256;
    l.z[1] = 65536-10*256;
    CHECK(vxl::render(t, l, input));
    auto* pose = vxl::save(t.color, 9, 20, 5, 1, 3);
    CHECK(pose && vxl::cached(pose) && !vxl::cached(model));

    Byte mask[] = {0,1, 0,0, 9,0};
    input.mask = mask;
    l.flags = vxl::shadow;
    l.offsets = 9;
    l.mask_x = -10;
    l.mask_y = -20;
    l.mask_w = 3;
    l.mask_h = 1;
    l.mask_stride = 6;
    l.mask_bpp = 2;
    CHECK(vxl::render(t, l, input));
    CHECK(stats().submits == before.submits);
    ra2::gpu::sync();
    const int at = 20*256 + 10;
    CHECK(*lit == 77 && pose[0] == 0 && pose[1] == 52 && pose[2] == 52 && pose[3] == 41 && pose[4] == 0);
    CHECK(t.color[at] == 0 && t.color[at+1] == 1 && t.color[at+2] == 0);
    CHECK(t.depth[at] == 40 && t.depth[at+1] == 40 && t.depth[at+2] == 50);
    void* data = pose;
    vxl::Rows rows(data, 5, 1);
    const Byte rle[] = {9,0, 0,1, 52,52,41, 0,1};
    CHECK(!std::memcmp(data, rle, sizeof(rle)));
    data = model;
    vxl::Rows ordinary(data, 5, 1);
    CHECK(data == model);

    const auto after = stats();
    const auto family = unsigned(Family::voxel);
    CHECK(!after.errors && after.calls[family] >= before.calls[family] + 8);
    CHECK(after.fallbacks[family] == before.fallbacks[family]);
    release(t.color);
    release(t.depth);
    std::puts("Metal: VXL lighting, ordered depth, shadow mask and indexed pose cache OK");
    return true;
}
