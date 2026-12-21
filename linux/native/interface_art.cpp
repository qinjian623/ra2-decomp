// SPDX-License-Identifier: GPL-3.0-or-later
#include "interface_art.h"
#include "../window/window.h"
#include "game_archive.h"
#include "shp_frame.h"
#include <algorithm>
#include <cstdio>
#include <optional>
#include <stdexcept>

namespace ra2::game {
static void check_palette(const std::vector<std::uint8_t>& bytes)
{
    if (bytes.size() != 768 || *std::max_element(bytes.begin(),bytes.end()) > 63)
        throw std::invalid_argument("expected a 256-color, 6-bit PAL file");
}

GameColors palette_colors(const std::vector<std::uint8_t>& bytes)
{
    check_palette(bytes);
    GameColors colors;
    for (int i = 0; i < 256; ++i)
        colors[i] = pixels::rgb((bytes[3*i]<<18) | (bytes[3*i+1]<<10) | (bytes[3*i+2]<<2));
    return colors;
}

// Main_Menu_Dialog_Proc uses the small sidebar button. OwnerDraw selects
// frames 2 and 4 for its normal and pressed states, respectively.
void install_menu_buttons(HWND dialog, bool report)
try {
    const auto sheet = read_resource("SDBTNANM.SHP", 16*1024*1024);
    const auto pal = read_resource("SDBTNANM.PAL", 768);
    check_palette(pal);
    std::vector<std::uint32_t> faces;
    int width = 0, height = 0;
    for (unsigned index : {2u, 4u}) {
        const auto frame = read_shp_frame(sheet, index);
        width = frame.width;
        height = frame.height;
        if (width < 1 || width > 800 || height < 1 || height > 600) return;
        if (faces.empty()) faces.reserve(frame.pixels.size() * 2);
        bool visible = false;
        for (auto color : frame.pixels) {
            if (!color) {
                faces.push_back(0);
                continue;
            }
            visible = true;
            const auto* rgb = pal.data() + 3*color;
            faces.push_back(0xff000000u | (rgb[0] << 18) | (rgb[1] << 10) | (rgb[2] << 2));
        }
        if (!visible) return;
    }
    if (window::set_button_images(dialog, faces.data(), width, height) && report)
        std::printf("ra2: menu buttons SDBTNANM.SHP %dx%d SDBTNANM.PAL, frames 2 and 4\n", width, height);
} catch (const std::exception&) {
    // A missing or incomplete sheet leaves all six standard buttons intact.
}

namespace {
// Coordinates are in the selected 800x600 or 640x480 layout. Scale the
// complete composition once; adjacent strips then share the same edge.
struct MenuCanvas {
    pixels::Canvas canvas;
    int width, height;

    void put(const IndexedFrame& frame, const GameColors& colors, int left, int top) const
    {
        auto scale = [](int pos, int dest, int src) {
            return (std::clamp(pos, 0, src) * dest + src - 1) / src;
        };
        const auto right = scale(left+frame.width,canvas.width,width);
        const auto bottom = scale(top+frame.height,canvas.height,height);
        const auto start = scale(left,canvas.width,width);
        for (int y = scale(top,canvas.height,height); y < bottom; ++y) {
            auto* dst = canvas.pixels + y*canvas.pitch;
            auto* row = frame.pixels.data() + (y*height/canvas.height-top)*frame.width;
            for (int x = start; x < right; ++x) {
                const auto color = row[x*width/canvas.width-left];
                if (color) dst[x] = colors[color];
            }
        }
    }

    std::optional<IndexedFrame> optional(const char* name, int index = 0) const
    try {
        auto frame = read_shp_frame(read_resource(name, 16*1024*1024),index);
        if (frame.width <= width && frame.height <= height) return frame;
        return {};
    } catch (const std::exception&) { return {}; }

    static std::optional<GameColors> optional_palette(const char* name)
    try {
        return palette_colors(read_resource(name,768));
    } catch (const std::exception&) { return {}; }

    // Same order as Fill_Surface_Rect. Keep shells that only supply the
    // large foreground usable even if an optional strip is damaged.
    void borders(const IndexedFrame& top, const GameColors& shell) const
    {
        const int left = width - top.width;
        put(top,shell,left,0);
        int y = top.height;
        if (auto strip = optional("SDBTNBKGD.SHP")) {
            const int count = (height-y)/strip->height;
            if (auto back = optional_palette("SHELL2.PAL")) {
                for (int i = 0; i < count; ++i) put(*strip,*back,left,y+i*strip->height);
            }
            if (auto slot = optional("SDBTNANM.SHP",10)) {
                if (auto colors = optional_palette("SDBTNANM.PAL")) {
                    for (int i = 0; i < count && y+i*slot->height < height; ++i)
                        put(*slot,*colors,width-slot->width,y+i*slot->height);
                }
            }
            y += count*strip->height;
        }
        if (auto foot = optional("SDBTM.SHP"))
            put(*foot,shell,width-foot->width,y == top.height ? height-foot->height : y);
    }
};
} // namespace

bool draw_menu_background(pixels::Canvas canvas, bool report)
{
    for (const auto& image : interface_images) {
        if (!image.menu_width) continue;
        const MenuCanvas screen{canvas,image.menu_width,3*image.menu_width/4};
        try {
            const auto frame = read_shp_frame(read_resource(image.name,32*1024*1024),0);
            if (frame.width > screen.width || frame.height > screen.height ||
                std::none_of(frame.pixels.begin(),frame.pixels.end(),[](auto v) { return v != 0; })) continue;
            const auto colors = palette_colors(read_resource(image.palette,768));
            auto top = screen.optional("SDTP.SHP");
            auto lower = screen.optional(screen.width == 640 ? "LWSCRNS.SHP" : "LWSCRNL.SHP");
            if (frame.width + (top ? top->width : 0) < screen.width ||
                frame.height + (lower ? lower->height : 0) < screen.height) continue;
            if (top) screen.borders(*top,colors);
            if (lower) screen.put(*lower,colors,0,screen.height-lower->height);
            screen.put(frame,colors,0,0);
            if (report) {
                std::printf("ra2: menu background %s %dx%d %s, center %04x\n",image.name,frame.width,
                            frame.height,image.palette,unsigned(canvas.pixels[(canvas.height/2)*canvas.pitch+canvas.width/2]));
                const auto right = canvas.width-1;
                std::printf("ra2: menu edges %04x %04x %04x %04x\n",unsigned(canvas.pixels[right]),
                            unsigned(canvas.pixels[(canvas.height/2)*canvas.pitch+right]),
                            unsigned(canvas.pixels[(canvas.height-1)*canvas.pitch]),
                            unsigned(canvas.pixels[(canvas.height-1)*canvas.pitch+right]));
            }
            return true;
        } catch (const std::exception&) {
            // Try the other size. Neither image is required for the trials.
        }
    }
    return false;
}
} // namespace ra2::game
