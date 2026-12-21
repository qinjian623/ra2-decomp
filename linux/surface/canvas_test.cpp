// SPDX-License-Identifier: GPL-3.0-or-later
#include "canvas.h"

#include <cstdlib>
#include <climits>
#include <cstdio>
#include <stdexcept>

using ra2::Canvas16;
using Pixels = std::vector<Canvas16::Pixel>;

static void check(bool ok, int line)
{
    if (!ok) {
        std::fprintf(stderr, "Canvas check failed at line %d\n", line);
        std::exit(1);
    }
}
#define CHECK(expr) check((expr), __LINE__)

static void test_pixels_and_lines()
{
    Pixels pixels(5 * 4);
    Canvas16 c(pixels, 5, 4);
    CHECK(c.fill(0xffff));
    CHECK(c.pixel(4, 3, 0x8001));
    CHECK(c.pixel(4, 3) == 0x8001 && pixels.back() == 0x8001);
    CHECK(!c.pixel(5, 0, 1) && !c.pixel(0, -1, 1));
    CHECK(c.pixel(-1, 1) == 0 && c.pixel(0, 4) == 0);
    CHECK(c.fill(0));
    CHECK(c.line(-3, 1, 9, 1, 0xf800));
    CHECK(c.line(2, 10, 2, -8, 0x7e0));
    CHECK(!c.line(5, -1, 5, 4, 0xffff));
    CHECK(c.line(4, 3, 4, 3, 0x1f));
    CHECK(pixels == Pixels({0, 0, 0x7e0, 0, 0,
                            0xf800, 0xf800, 0x7e0, 0xf800, 0xf800,
                            0, 0, 0x7e0, 0, 0,
                            0, 0, 0x7e0, 0, 0x1f}));

    // Original XSurface omits the final pixel on diagonal lines.
    CHECK(c.fill(0));
    CHECK(c.line(4, 3, 0, -1, 1));
    CHECK(pixels == Pixels({0, 1, 0, 0, 0,
                            0, 0, 1, 0, 0,
                            0, 0, 0, 1, 0,
                            0, 0, 0, 0, 0}));
    CHECK(c.fill(0));
    CHECK(c.rect(-2, 1, 6, 3, 2));
    CHECK(pixels == Pixels({0, 0, 0, 0, 0,
                            2, 2, 2, 2, 0,
                            0, 0, 0, 2, 0,
                            2, 2, 2, 2, 0}));
}

static void test_clipping()
{
    // Exercise both alignments on alternating odd-width rows and partial clips.
    for (int width = 1; width <= 8; ++width) {
        Pixels pixels(width * 4);
        Canvas16 c(pixels, width, 4);
        for (int x = -width; x <= width; ++x) {
            for (int w = 0; w <= width * 2; ++w) {
                CHECK(c.fill(0x1234));
                bool result = c.fill_rect(x, -1, w, 4, 0xabcd);
                bool touched = false;
                for (int i = 0; i < static_cast<int>(pixels.size()); ++i) {
                    bool inside = x <= i % width && i % width < x + w && i / width < 3;
                    touched |= inside;
                    CHECK(pixels[i] == (inside ? 0xabcd : 0x1234));
                }
                CHECK(result == touched);
            }
        }
        CHECK(!c.rect(INT_MIN, 0, 2, 1, 9));
        CHECK(!c.fill_rect(INT_MAX, 0, 1, 1, 9));
        CHECK(!c.fill_rect(0, 0, 3, -1, 9));
        CHECK(c.line(INT_MIN, 1, INT_MAX, 1, 0x9876));
        CHECK(c.pixel(0, 1) == 0x9876);
    }
}

static void test_blit()
{
    Pixels sprite{1, 2, 0, 4, 0, 6};
    Pixels dest(4 * 3);
    Canvas16 source(sprite, 3, 2), target(dest, 4, 3);
    for (bool transparent : {false, true}) {
        for (int y = -3; y <= 3; ++y) {
            for (int x = -4; x <= 4; ++x) {
                CHECK(target.fill(42));
                Pixels expected(dest);
                bool touched = false;
                for (int row = 0; row < 2; ++row) {
                    for (int col = 0; col < 3; ++col) {
                        if (x + col < 0 || x + col >= 4 || y + row < 0 || y + row >= 3)
                            continue;
                        auto value = sprite[row * 3 + col];
                        if (!transparent || value != 0)
                            expected[(row + y) * 4 + col + x] = value;
                        touched = true;
                    }
                }
                CHECK(target.blit(x, y, source, transparent) == touched);
                CHECK(dest == expected);
            }
        }
    }

    CHECK(source.blit(1, 0, source, true));
    CHECK(sprite == Pixels({1, 1, 2, 4, 4, 6}));
    CHECK(source.blit(-1, -1, source));
    CHECK(sprite == Pixels({4, 6, 2, 4, 4, 6}));
}

static void test_invalid_size()
{
    Pixels pixels(4);
    for (auto size : {0, -1, INT_MAX, 3}) {
        try {
            Canvas16 invalid(pixels, size, 2);
            CHECK(false);
        } catch (const std::invalid_argument &) {
        }
    }
    Canvas16 view(pixels, 2, 2);
    pixels.clear();
    try {
        view.fill(1);
        CHECK(false);
    } catch (const std::logic_error &) {
    }
}

int main()
{
    test_pixels_and_lines();
    test_clipping();
    test_blit();
    test_invalid_size();
}
