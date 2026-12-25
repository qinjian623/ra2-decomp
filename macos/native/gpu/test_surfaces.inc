// SPDX-License-Identifier: GPL-3.0-or-later
bool batch_test()
{
    using namespace ra2::gpu;
    constexpr int pitch = 134, height = 37, n = pitch * height;
    auto* a = static_cast<unsigned char*>(allocate(n));
    auto* b = static_cast<unsigned char*>(allocate(n));
    CHECK(a && b && managed(a, n) && managed(a + n - 1) && !managed(a + 1, n));
    CHECK(!fill(a + n - 2, pitch, 2, 2, 1, 3));
    CHECK(fill(a, pitch, 2, pitch / 2, height, 0x0701));
    CHECK(fill(a + 2, pitch, 2, 64, height - 1, 0xfefe));
    CHECK(copy565(b, pitch, 67, height, a, pitch, 67, height, 0, 0, 67, height, false));
    CHECK(copy565(b + 6, pitch, 64, height, b, pitch, 64, height, 0, 0, 64, height, true));
    CHECK(stats().submits == 0);
    { DrawLock lock; touch(b); }
    CHECK(stats().submits == 0);
    touch(b + 1);
    CHECK(stats().submits == 1);
    for (int y = 0; y < height; ++y) {
        const auto* row = reinterpret_cast<const unsigned short*>(b + y * pitch);
        for (int x = 0; x < 67; ++x) {
            int from = x >= 3 ? x - 3 : x;
            CHECK(row[x] == (y != height - 1 && from > 0 && from <= 64 ? 0xfefe : 0x0701));
        }
    }
    set_verify(true);
    const auto before = stats();
    for (int dy = -36; dy <= 36; ++dy) {
        int dx = (dy * dy * 13) % 67;
        std::memset(a, 0, n);
        Verify test;
        CHECK(line(a, pitch, 2, dx, dy, 0x17a9));
        int x = 0, y = dy < 0 ? -dy : 0, ay = std::abs(dy), step = dy < 0 ? -1 : 1;
        const int len = std::max(dx, ay) + (!dx || !dy);
        int delta = 2 * std::min(dx, ay) - std::max(dx, ay);
        for (int t = 0; t < len; ++t) {
            reinterpret_cast<unsigned short*>(a + y * pitch)[x] = 0x17a9;
            if (dx > ay) ++x;
            else y += step;
            if (delta > 0) {
                if (dx > ay) y += step;
                else ++x;
                delta -= 2 * std::max(dx, ay);
            }
            delta += 2 * std::min(dx, ay);
        }
    }
    unsigned char data[512]{};
    for (int i = 0; i < 4; ++i) {
        std::memset(a, 0, n);
        std::memset(data, i * 79, sizeof(data));
        Verify test;
        CHECK(glyph(a + 2, pitch, 53, 36, 0x54ab, data, 12, 3));
        for (int y = 0; y < 36; ++y)
            for (int x = 0; x < 53; ++x)
                if (data[y * 12 + (x+3)/8] & (128 >> ((x+3) & 7)))
                    reinterpret_cast<unsigned short*>(a + y * pitch)[x+1] = 0x54ab;
    }
    set_verify(false);
    const auto after = stats();
    CHECK(after.comparisons[unsigned(Family::surface)] - before.comparisons[unsigned(Family::surface)] == 73);
    CHECK(after.comparisons[unsigned(Family::text)] - before.comparisons[unsigned(Family::text)] == 4);
    for (unsigned i = 0; i < unsigned(Family::count); ++i) CHECK(!after.mismatches[i]);
    // Grow the checked region in both directions through source aliases.
    // Each copy must see preceding writes in the same GPU batch. Cycle more
    // surface sizes than the verification cache retains, then revisit them.
    set_verify(true);
    for (int k = 0; k < 32; ++k) {
        const int bytes = n + (k < 16 ? k : 31 - k) * 128;
        auto* base = static_cast<unsigned char*>(allocate(bytes));
        CHECK(base);
        for (int i = 0; i < bytes; ++i) base[i] = (i * 29 + k) & 255;
        auto* row = base + bytes - pitch;
        {
            Verify test;
            CHECK(fill(row + 58, pitch, 2, 7, 1, 0x4646));
            CHECK(copy565(row + 46, pitch, 41, 1, row + 2, pitch, 41, 1, 0, 0, 41, 1, true));
            CHECK(copy565(row, pitch, 46, 1, row + 42, pitch, 46, 1, 0, 0, 46, 1, true));
            std::memset(row + 58, 0x46, 14);
            std::memmove(row + 46, row + 2, 82);
            std::memmove(row, row + 42, 92);
        }
        release(base);
    }
    set_verify(false);
    const auto aliases = stats();
    CHECK(aliases.comparisons[unsigned(Family::surface)] - after.comparisons[unsigned(Family::surface)] == 32);
    CHECK(!aliases.mismatches[unsigned(Family::surface)] && !aliases.errors);
    release(a);
    release(b);
    CHECK(!managed(a) && !managed(b) && !after.errors);
    std::puts("Metal: queued copy, overlap, 32 mirror alias checks, managed ranges, 73 lines and four clipped glyphs OK");
    return true;
}

bool particle_and_image_test()
{
    using namespace ra2::gpu;
    using Pixel = unsigned short;
    constexpr int width = 63, stride = 69, height = 79;
    constexpr int count = height * stride;
    auto* dst = static_cast<Pixel*>(allocate(count * 2));
    auto* indices = static_cast<unsigned char*>(allocate(count));
    CHECK(dst && indices);
    Pixel colors[256], red[256], expected[count];
    for (int i = 0; i < 256; ++i) {
        colors[i] = Pixel(i * 33757);
        red[i] = (i * 5 + 13) & 255;
    }
    for (int i = 0; i < count; ++i) {
        indices[i] = (i * 17 + 7) & 255;
        dst[i] = expected[i] = Pixel(0x25d6 + i);
    }
    const auto start = stats();
    CHECK(indexed(indices, stride, 1, width, height, indices, stride, red, false));
    CHECK(indexed(dst, stride*2, 2, width, height, indices, stride, colors, true));
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            int i = (height - 1 - y)*stride + x;
            expected[y * stride + x] = colors[red[(i * 17 + 7) & 255]];
        }
    std::vector<PointColor> marks{{15,7,1},{21,15,0x31a2},{15,7,0x735f},{0,0,0},{15,7,0xffff}};
    for (auto p : marks) expected[stride*p.y + p.x] = Pixel(p.color);
    CHECK(sparks(dst, stride*2, height, marks));
    int i = 34 * stride;
    for (Pixel a : {0, 1, 63, 126, 127, 255}) {
        for (int z : {-1, 369, 370, 371}) {
            Pixel depth = 370;
            CHECK(particle(dst + i, &a, &depth, z, 239, 131, 59));
            auto scale = [=](int c) { return a < 127 ? c * a >> 7 : c; };
            if (a && z < depth)
                expected[i] = Pixel((scale(239)>>3)<<11 | (scale(131)>>2)<<5 | (scale(59)>>3));
            ++i;
        }
    }
    CHECK(fade_credits(dst, stride*2, width, height));
    for (int y = 0; y < height; ++y) {
        int edge = std::min(y, height-1-y);
        if (edge >= 32) continue;
        int brightness = 255 - std::min(256 - 8*edge, 255);
        for (int x = 0; x < width; ++x) {
            auto& color = expected[y*stride + x];
            int value = 0;
            for (int mask : {0xf800, 0x07e0, 0x1f})
                value |= (((color & mask) * brightness) >> 8) & mask;
            color = Pixel(value);
        }
    }
    CHECK(stats().submits == start.submits);
    touch(dst);
    CHECK(stats().submits == start.submits + 1 && !stats().errors);
    CHECK(!std::memcmp(dst, expected, sizeof(expected)));
    release(indices);
    release(dst);
    std::puts("Metal: in-place masks, flipped indexed images, overlapping glints, particles and credits OK");
    return true;
}
