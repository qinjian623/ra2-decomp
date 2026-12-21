// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string_view>
#include "../font/localization.h"

namespace ra2::pixels {
using Color = unsigned short;
constexpr Color rgb(unsigned c)
{
    return ((c >> 8) & 0xf800) | ((c >> 5) & 0x07e0) | ((c >> 3) & 0x001f);
}

constexpr Color paper = rgb(0xe9f1e9), muted = rgb(0x97b5b8), amber = rgb(0xffc768);
constexpr Color dark = rgb(0x0d1a23), border = rgb(0x32464c), cyan = rgb(0x6af2cf);

// Small bitmap labels stay readable without an installed game font.
inline const unsigned char* glyph(char c)
{
    if (c >= 'a' && c <= 'z') c -= 32;
    static const unsigned char shapes[][7] = {
        {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {15,16,16,16,16,16,15},
        {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
        {15,16,16,23,17,17,15}, {17,17,17,31,17,17,17}, {14,4,4,4,4,4,14},
        {7,2,2,2,2,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
        {17,27,21,21,17,17,17}, {17,25,21,21,19,17,17}, {14,17,17,17,17,17,14},
        {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17},
        {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14},
        {17,17,17,17,17,10,4}, {17,17,17,21,21,21,10}, {17,17,10,4,10,17,17},
        {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31},
        {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,2,4,8,31},
        {30,1,1,14,1,1,30}, {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
        {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14},
        {14,17,17,15,1,1,14}, {0,0,0,31,0,0,0}, {0,0,4,14,4,0,0},
        {1,1,2,4,8,16,16}, {0,0,0,0,0,4,8}, {0,4,21,14,21,4,0}, {},
        {0,0,0,0,0,6,6}, {0,6,6,0,6,6,0}, {0,0,0,0,0,0,31},
        {14,17,1,2,4,0,4},
        // Printable keys that can be assigned in the keyboard dialog.
        {0,0,31,0,31,0,0}, {0,6,6,0,6,6,4}, {4,4,8,0,0,0,0},
        {8,4,0,0,0,0,0}, {14,8,8,8,8,8,14}, {14,2,2,2,2,2,14},
        {16,16,8,4,2,1,1}, {4,4,4,4,4,0,4}, {24,25,2,4,8,19,3}
    };
    static constexpr char order[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-+/,* .:_?=;'`[]\\!%";
    static_assert(sizeof(shapes)/sizeof(*shapes) == sizeof(order)-1);
    const char* pos = std::strchr(order, c);
    return pos && *pos ? shapes[pos - order] : shapes[41];
}

struct Canvas {
    Color* pixels;
    int pitch, width, height;

    void box(int x, int y, int w, int h, Color color)
    {
        int left = std::max(x,0), right = std::min(x+w,width);
        if (left >= right) return;
        for (int row = std::max(y,0); row < std::min(y+h,height); ++row)
            std::fill(pixels + row*pitch + left, pixels + row*pitch + right, color);
    }

    void label(int x, int y, const char* text, Color color, int scale = 2)
    {
        if (i18n::draw_label(*this, x, y, text, color, scale)) return;
        literal(x, y, text, color, scale);
    }

    // Key names are literal, even if a key is also a translated menu word.
    void literal(int x, int y, std::string_view text, Color color, int scale = 1)
    {
        for (char ch : text) {
            const auto* bits = glyph(ch);
            for (int row = 0; row < 7; ++row)
                for (int col = 0; col < 5; ++col)
                    if (bits[row] & (16 >> col))
                        box(x + col*scale, y + row*scale, scale, scale, color);
            x += 6*scale;
        }
    }

    void diamond(int x, int y, int radius, Color fill)
    {
        for (int j = -radius; j <= radius; ++j) {
            int dx = 2 * (radius - std::abs(j));
            box(x-dx, y+j, 2*dx + 1, 1, fill);
        }
    }

    void marker(int x, int y, const char* letter, Color color)
    {
        diamond(x,y,7,dark);
        diamond(x,y,6,color);
        diamond(x,y,4,dark);
        box(x-2, y-25, 5, 27, dark);
        box(x-1, y-25, 2, 25, color);
        box(x-14, y-45, 29, 27, dark);
        box(x-12, y-43, 25, 23, color);
        label(x-5, y-39, letter, dark);
    }

    template<typename Point>
    void line(Point a, Point b, int radius, Color color)
    {
        int dx = b.x-a.x, dy = b.y-a.y;
        int steps = std::max(std::abs(dx), std::abs(dy));
        for (int i = 0; i < steps; ++i) {
            box(a.x + dx*i/steps - radius, a.y + dy*i/steps - radius,
                radius*2+1, radius*2+1, color);
        }
    }
};
} // namespace ra2::pixels
