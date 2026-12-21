// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <system_error>
#include "file_path.h"
#include <string>
#include "voxel_view.h"
#include "game_archive.h"
#include "input_events.h"
#include "screen.h"
#include "../map/tiles/tiles.h"
#include "ccfile.h"
#include "keyboard.h"

extern KeyboardClass* Keyboard;

namespace ra2::game {
std::unique_ptr<voxel::Model> load_model(const char* name)
try {
    namespace fs = std::filesystem;
    if (!name || !*name) return {};
    using Alias = std::optional<ra2::files::FileAlias>;
    Alias geometry, animation, light, colors;
    const auto available = [](const char* file) {
        return CCFileClass(file).Is_Available(0) ? file : nullptr;
    };
    auto motion = fs::path(name).replace_extension(".HVA");
    const char *hva = nullptr, *vpl = nullptr, *palette = nullptr;
    if (fs::path(name).has_parent_path()) {
        const auto path = fs::absolute(name).lexically_normal();
        geometry.emplace(path.c_str());
        name = geometry->name();
        auto adjacent = [&](Alias& file, const fs::path& leaf) -> const char* {
            try {
                file.emplace((path.parent_path() / leaf).c_str());
                return file->name();
            } catch (const std::system_error& error) {
                if (error.code() != std::errc::no_such_file_or_directory) throw;
                return nullptr;
            }
        };
        // Never animate an external model with an unrelated HVA in a MIX.
        hva = adjacent(animation, motion.filename());
        vpl = adjacent(light, "VOXELS.VPL");
        palette = adjacent(colors, "UNITTEM.PAL");
    } else {
        if (std::strlen(name) >= _MAX_PATH || !available(name)) return {};
        hva = available(motion.c_str());
    }
    if (!vpl && !palette) {
        vpl = available("VOXELS.VPL");
        palette = available("UNITTEM.PAL");
    }
    auto model = std::make_unique<voxel::Model>(name, hva, vpl, palette);
    if (!model->valid()) return {};
    return model;
} catch (const std::system_error& e) {
    std::fprintf(stderr, "ra2: model: %s\n", e.what());
    return {};
}

namespace {
using namespace ra2::pixels;
struct Viewer {
    static constexpr int size = 512;
    static constexpr int center = size / 2;
    static constexpr int top = 88, bottom = 548;
    Screen screen{960,640};
    DSurface image{size,size,true};
    voxel::Model& model;
    voxel::Pose pose{0,8,true,true,true};
    std::string name;
    int scale = 4;
    bool playing = true;

    Viewer(voxel::Model& model, const char* file) :
        model(model), name(std::filesystem::path(file).filename().string()) {}

    bool draw()
    {
        if (!screen.frame()) return false;
        void* pixels = image.Lock();
        if (!pixels) return false;
        Canvas background{static_cast<Color*>(pixels),image.Stride()/2,size,size};
        const auto tile = rgb(0x22373d);
        background.box(0,0,size,size,tile);
        for (int y = 0; y < size; ++y) {
            for (int x = ((2*y) % 32); x < size; x += 32) {
                background.box(x,y,1,1,border);
                background.box(size-1-x,y,1,1,border);
            }
        }
        if (!image.Unlock() || !model.draw(image,center,center,pose)) return false;
        auto* source = static_cast<const Color*>(image.Lock());
        if (!source) return false;
        bool painted = screen.draw([&](Canvas canvas) {
            canvas.box(0,0,960,640,dark);
            canvas.label(28,21,"VOXEL",paper,3);
            if (!i18n::draw_name(canvas,29,53,234,name,muted)) {
                char short_name[40]{};
                int n = 0;
                for (const char* p = name.c_str(); *p && n < 39;) {
                    auto code = SDL_StepUTF8(&p,nullptr);
                    short_name[n++] = code >= 32 && code < 127 ? char(code) : '?';
                }
                canvas.label(29,57,short_name,muted,1);
            }
            char text[80];
            std::snprintf(text,sizeof(text),"LAYERS %u    FRAME %u/%u    FACING %u/32    ZOOM %dX",
                          model.layers(),pose.frame+1,model.frames(),pose.facing+1,scale);
            canvas.label(285,37,text,cyan);
            for (int y = top; y < bottom; ++y) {
                const int iy = (y - top - (bottom-top)/2 + size*scale/2) / scale;
                auto* row = source + iy*(image.Stride()/2);
                for (int x = 0; x < 960; ++x) {
                    int ix = (x - 480 + size*scale/2) / scale;
                    if (ix >= 0 && ix < size) canvas.pixels[y*canvas.pitch + x] = row[ix];
                }
            }
            canvas.box(0,top-1,960,1,border);
            canvas.box(0,bottom,960,1,border);
            canvas.label(28,568,"LEFT/RIGHT TURN    UP/DOWN FRAME    +/- ZOOM    SPACE PLAY/PAUSE    ESC BACK",paper);
            canvas.label(28,604,"S  SHADOW",pose.shadow ? cyan : muted);
            canvas.label(224,604,"Z  DEPTH",pose.depth ? cyan : muted);
            canvas.label(414,604,"L  LIGHTING",pose.lighting ? cyan : muted);
            canvas.label(658,604,playing ? "PLAYING" : "PAUSED",playing ? cyan : amber);
        });
        return image.Unlock() && painted;
    }

    bool input(int key)
    {
        if (key & WWKEY_RLS_BIT) return false;
        switch (key & 255) {
        case VK_LEFT: pose.facing = (pose.facing + 31) % 32; break;
        case VK_RIGHT: pose.facing = (pose.facing + 1) % 32; break;
        case VK_UP: playing = false; pose.frame = (pose.frame + 1) % model.frames(); break;
        case VK_DOWN: playing = false; pose.frame = (pose.frame + model.frames() - 1) % model.frames(); break;
        case VK_ADD: case VK_OEM_PLUS: scale = std::min(16,scale*2); break;
        case VK_SUBTRACT: case VK_OEM_MINUS: scale = std::max(1,scale/2); break;
        case VK_SPACE: playing = !playing; break;
        case 'S': pose.shadow = !pose.shadow; break;
        case 'Z': pose.depth = !pose.depth; break;
        case 'L': pose.lighting = !pose.lighting; break;
        default: return false;
        }
        return true;
    }
};
} // namespace

int voxel_view(const char* name, bool self_test)
{
    Packages packages;
    packages.mount_core();
    for (const auto& entry : tiles::theater_archives("TEMPERATE"))
        packages.optional(entry.c_str());
    auto model = load_model(name);
    if (!model) {
        std::fprintf(stderr,"ra2: cannot load %s, companion HVA or VOXELS.VPL\n",name);
        return 1;
    }
    std::printf("ra2: %s, %u voxel layers, %u animation frames\n",name,model->layers(),model->frames());
    Viewer viewer(*model,name);
    if (!viewer.draw()) return 1;
    if (self_test) {
        for (auto scan : {SDL_SCANCODE_RIGHT,SDL_SCANCODE_DOWN,SDL_SCANCODE_MINUS,
                          SDL_SCANCODE_S,SDL_SCANCODE_Z,SDL_SCANCODE_L}) {
            if (!events::push_key(scan)) return 1;
            const auto start = SDL_GetTicks();
            while (MainWindow && SDL_GetTicks()-start < 1500) {
                if (!Keyboard->Check()) Sleep(1);
                else if (viewer.input(Keyboard->Get())) break;
            }
            if (!MainWindow || !viewer.draw()) return 1;
        }
        return viewer.pose.facing == 9 && viewer.pose.frame == model->frames()-1 && viewer.scale == 2 &&
               !viewer.pose.shadow && !viewer.pose.depth && !viewer.pose.lighting && !viewer.playing ? 0 : 1;
    }
    auto next = SDL_GetTicks();
    while (MainWindow) {
        bool dirty = false;
        while (MainWindow && Keyboard->Check()) {
            int key = Keyboard->Get();
            if ((key & 255) == VK_ESCAPE) return 0;
            dirty |= viewer.input(key);
        }
        auto now = SDL_GetTicks();
        if (GameInFocus && viewer.playing && model->frames() > 1 && now >= next) {
            viewer.pose.frame = (viewer.pose.frame + 1) % model->frames();
            next = now + 100;
            dirty = true;
        }
        if (dirty && MainWindow && !viewer.draw()) return 1;
        Sleep(GameInFocus ? 12 : 60);
    }
    return 0;
}
} // namespace ra2::game
