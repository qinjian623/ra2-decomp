// SPDX-License-Identifier: GPL-3.0-or-later
#include "model.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>
#include "always.h"
#include "_surface.h"
#include "cd.h"
#include "components.h"
#include "dsurface.h"
#include "game_directory.h"
#include "globals.h"
#include "keyboard.h"
#include "mixfile.h"
#include "voxlib.h"
#include "window.h"
#include "winstub.h"

extern bool WindowedMode;
extern KeyboardClass* Keyboard;

namespace {
using namespace ra2::voxel;
constexpr unsigned short red = 0xf800, green = 0x07e0, blue = 0x001f, untouched = 0x1234;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "voxel test %d: %s\n", __LINE__, #expr); \
    std::abort(); } } while (false)

constexpr int width = 81, height = 49;
using Image = std::vector<unsigned short>;
Image draw(DSurface& surface, Model& model, Pose pose = {}, int x = 40, int y = 24)
{
    CHECK(surface.Fill(untouched));
    auto* pixels = static_cast<unsigned short*>(surface.Lock());
    CHECK(pixels && model.draw(surface,x,y,pose));
    Image image;
    for (int row = 0; row < height; ++row) {
        image.insert(image.end(), pixels, pixels + width);
        pixels += surface.Stride() / 2;
    }
    CHECK(surface.Unlock());
    return image;
}

int count(const Image& image, unsigned short value)
{
    return std::count(image.begin(),image.end(),value);
}

void check_prism(DSurface& screen)
{
    Model box("box.vxl","box.HVA");
    CHECK(box.valid() && box.frames() == 2 && box.layers() == 1);
    auto front = draw(screen,box);
    CHECK(count(front,red) == 20 && count(front,untouched) == width*height-20);
    auto shifted = draw(screen,box,{1});
    CHECK(shifted != front && shifted == draw(screen,box,{},48,24));
    Pose ahead;
    ahead.forward = 8.f;
    CHECK(draw(screen,box,ahead) == shifted);
    CHECK(screen.Fill(untouched) && box.draw_clipped(screen,40,24,40,24,5,4));
    CHECK(screen.Get_Pixel(Point2D(40,24)) == red && screen.Get_Pixel(Point2D(39,24)) == untouched);
    CHECK(screen.Get_Pixel(Point2D(40,23)) == untouched);
    CHECK(draw(screen,box,{2}) == front);
    CHECK(count(draw(screen,box,{},0,24),red) < 20);
    CHECK(count(draw(screen,box,{},width-1,24),red) < 20);
    CHECK(count(draw(screen,box,{},40,0),red) < 20);
    CHECK(count(draw(screen,box,{},40,height-1),red) < 20);
    CHECK(count(draw(screen,box,{},-100,-100),untouched) == width*height);
    auto shadow = draw(screen,box,{0,8,true});
    CHECK(count(shadow,red) == 20 && count(shadow,(untouched >> 1) & 0x7bef) == 4);
    CHECK(draw(screen,box) == front);
    Model embedded("box.vxl","box.hva",nullptr);
    CHECK(embedded.valid() && embedded.layers() == 1 && embedded.frames() == 2);
    CHECK(draw(screen,embedded) == front && draw(screen,embedded,{1}) == shifted);
    CHECK(!Model("no_palette.vxl",nullptr,nullptr).valid());
    Model separate("no_palette.vxl",nullptr,nullptr,"unittem.pal");
    CHECK(separate.valid() && count(draw(screen,separate),green) == 20);
    Model local_colors("box.vxl","box.hva",nullptr,"unittem.pal");
    CHECK(local_colors.valid() && count(draw(screen,local_colors),green) == 20);
    CHECK(draw(screen,box) == front);
    Model theater("box.vxl","box.hva","voxels.vpl","unittem.pal");
    CHECK(theater.valid() && count(draw(screen,theater),green) == 20);
    std::array<unsigned char,256> remap{};
    remap[1] = 3;
    Pose player;
    player.remap = &remap;
    CHECK(count(draw(screen,box,player),blue) == 20 && draw(screen,box) == front);

    Model lit("lit.vxl",nullptr);
    CHECK(lit.valid() && lit.frames() == 1);
    CHECK(count(draw(screen,lit),blue) == 20);
    CHECK(draw(screen,lit,{0,8,false,false,false}) == front);
    Model pair("double.vxl","double.hva");
    CHECK(pair.valid() && pair.layers() == 2);
    Pose depth;
    depth.depth = true;
    auto image = draw(screen,pair,depth);
    CHECK(count(image,red) == 24 && count(image,green) == 24);
    Model bare("bare.vxl",nullptr);
    CHECK(bare.valid() && draw(screen,bare) == front);
    Model reverse("sparse.vxl","reverse.hva");
    CHECK(reverse.valid());
    Model bare_reverse("bare.vxl","reverse.hva");
    CHECK(bare_reverse.valid());
    for (auto* model : {&box,&bare,&bare_reverse,&reverse,&pair}) {
        for (unsigned facing = 0; facing < 32; ++facing) {
            for (unsigned flags = 0; flags < 4; ++flags) {
                Pose pose{0,facing,false,bool(flags & 1),bool(flags & 2)};
                auto frame = draw(screen,*model,pose);
                CHECK(count(frame,red) && count(frame,red) + count(frame,green) +
                      count(frame,untouched) == width*height);
            }
        }
    }
    CHECK(draw(screen,box) == front);
}

void check_files(DSurface& screen)
{
    for (auto* name : {"missing.vxl","cut.vxl","short.vxl","layers.vxl","info.vxl","offset.vxl",
                       "column.vxl","back.vxl","skip.vxl","empty.vxl","run.vxl","norm.vxl","size.vxl"}) {
        Model invalid(name,nullptr);
        CHECK(!invalid.valid() && !invalid.layers() && !invalid.frames() && !invalid.draw(screen,0,0));
    }
    for (auto* name : {"missing.hva","short.hva","cut.hva","frames.hva","zero.hva","nan.hva","double.hva"})
        CHECK(!Model("box.vxl",name).valid());
    CHECK(!Model("box.vxl",nullptr,"short.vpl").valid());
    CHECK(!Model("box.vxl",nullptr,"voxels.vpl","missing.pal").valid());
    Model large("large.vxl",nullptr);
    CHECK(large.valid() && !large.draw(screen,40,24));
    Model edge("edge.vxl",nullptr);
    CHECK(edge.valid() && edge.draw(screen,40,24,{0,8,false,true}));
    CHECK(screen.Fill(untouched));
    CHECK(Model("box.vxl",nullptr).draw(screen,40,24,{0,8,false,true}));
}
} // namespace

int main()
{
    ra2::EngineComponents components;
    CHECK(components && ra2::platform::set_game_directory("."));
    CD::Set_Required_Disk(DISK_LOCAL);
    CHECK(ra2::window::initialize());
    ProgramInstance = GetModuleHandleA(nullptr);
    MainThread = reinterpret_cast<HANDLE>(GetCurrentThreadId());
    KeyboardClass keyboard;
    Keyboard = &keyboard;
    WindowedMode = GameInFocus = HicolorFlag = true;
    Create_Main_Window(ProgramInstance,SW_SHOWNORMAL,800,600);
    CHECK(MainWindow);
    Prep_Direct_Draw();
    CHECK(DirectDrawObject && Set_Video_Mode(MainWindow,800,600,16));
    {
        std::unique_ptr<DSurface> primary(DSurface::Create_Primary());
        VisibleSurface = primary.get();
        CHECK(primary && primary->Bytes_Per_Pixel() == 2);
        DSurface target(width,height,true);
        MixFileClass package("MODELS.MIX",nullptr);
        CHECK(package.Entry_Count() == 4);
        VoxelDrawSystem::Disable_Lighting();
        VoxelDrawSystem::Enable_ZBuffer();
        VoxelNormalTranslateTable[1] = 11;
        VoxelPaletteTranslateTable[2][3] = 77;
        check_prism(target);
        CHECK(package.Cache());
        check_files(target);
        check_prism(target);
        CHECK(!VoxelDrawSystem::EnableLighting && VoxelDrawSystem::EnableZBuffer);
        CHECK(VoxelNormalTranslateTable[1] == 11 && VoxelPaletteTranslateTable[2][3] == 77);
        VisibleSurface = nullptr;
    }
    PaletteSurface = nullptr;
    Reset_Video_Mode();
    DestroyWindow(MainWindow);
    Keyboard = nullptr;
    ra2::window::shutdown();
    std::puts("VXL/HVA/VPL rendering, MIX cache, lighting, shadows, direction, depth and file checks OK");
}
