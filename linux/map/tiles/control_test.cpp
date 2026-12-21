// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"
#include "_convert.h"
#include "ccini.h"
#include "ccfile.h"
#include "xstraw.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include "_rect.h"
#include "_surface.h"
#include "_tactica.h"
#include "abuffer.h"
#include "alphalighting.h"
#include "cd.h"
#include "components.h"
#include "dsurface.h"
#include "game_directory.h"
#include "isotype.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rules.h"
#include "cell.h"
#include "rules.h"
#include "scenario.h"
#include "tactical.h"
#include "palette.h"
#include "lightcon.h"
#include "keyboard.h"
#include "window.h"
#include "winstub.h"
#include "zbuffer.h"

extern bool WindowedMode;
extern KeyboardClass* Keyboard;

namespace {
using Tile = IsometricTileTypeClass;
constexpr unsigned red = 0xf800, green = 0x07e0, blue = 0x001f, untouched = 0x1234;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "tile test %d: %s\n", __LINE__, #expr); \
    std::abort(); } } while (false)

void check_control(DSurface& target)
{
    const int original = AbstractTypes.Count();
    RulesClass rules;
    ScenarioClass scenario;
    Rule = &rules;
    Scen = &scenario;
    CCINIClass settings;
    CCFileClass rules_file("RULESMD.INI");
    CHECK(settings.Load(rules_file,false,false) && Rule->Land_Types(settings));
    Tactical camera;
    camera.TacPixelX = -80;
    camera.TacPixelY = 570;
    ABuffer alpha(target.Get_Rect());
    ZBuffer depth(target.Get_Rect());
    LogicalSurface = &target;
    TacticalRect = target.Get_Rect();
    AlphaBuffer = &alpha;
    DepthBuffer = &depth;
    Map.MapClass::One_Time();
    auto load = [&](TheaterType theater, bool reuse) {
        const bool snow = theater == THEATER_SNOW;
        Scen->Theater = theater;
        Map.MapClass::Set_Map_Dimensions(Rect(0,0,24,20),true,0,true);
        if (reuse) Tile::Clear_Use_Counts();
        else Tile::Read_Control_File(Scen->Theater,true);
        CHECK(Tile::CellShadowShapes != nullptr);
        for (auto* shape : SlopeZShapes) CHECK((shape == nullptr) == snow);
        CHECK(TileDrawers.Count() == 1 && Tile::ClearTile == ISOTILE_CLEAR);
        CHECK(IsometricTileTypes.Count() == (snow ? 3 : 4));
        CHECK(Tile::TileInsertTypes.Count() == (snow ? 0 : 1));
        CCFileClass packed("TEST.BIN");
        FileStraw data(packed);
        CHECK(Map.MapClass::Read_Binary_5(data));
        Tile::Load_Tiles(false,false);
        Map.MapClass::Set_Local_Dimensions(Rect(2,2,20,12));
        Map.Reset_Iterator();
        int n = 0;
        while (auto* cell = Map.Iterate()) {
            ++n;
            cell->Recalc_Attributes();
            cell->Init_Drawer(TileDrawers[0]);
        }
        CHECK(n == 940);
        auto& center = Map[Cell(20,20)];
        auto& road = Map[Cell(21,20)];
        CHECK(center.ITType == (snow ? 2 : 3) && center.IsIceGrowthAllowed);
        CHECK(center.Land == (snow ? LAND_ROUGH : LAND_WATER));
        CHECK(center.Passability == (snow ? PASSABLE_LAND : PASSABLE_WATER));
        CHECK(road.Land == LAND_ROAD && road.Ramp == 3 && road.SubTile == 1);
        CHECK(Map[Cell(18,20)].Height == 1);
        CHECK(target.Fill(untouched));
        camera.Draw_Tiles(TacticalRect,TacticalRect);
        auto pixel = [&](int x, int y) { return target.Get_Pixel(Point2D(x,y)); };
        CHECK(pixel(80,45) == (snow ? green : blue));
        CHECK(pixel(110,60) == (snow ? red : green));
        CHECK(pixel(80,15) == (snow ? blue : red));
        Map.Free_Cells();
    };
    load(THEATER_TEMPERATE,false);
    load(THEATER_TEMPERATE,true);
    load(THEATER_SNOW,false);
    load(THEATER_TEMPERATE,false);
    Map.Shutdown();
    Map.Array.Clear();
    while (IsometricTileTypes.Count()) delete IsometricTileTypes[0];
    while (Tile::TileInsertTypes.Count()) {
        delete Tile::TileInsertTypes[0];
        Tile::TileInsertTypes.Delete_Index(0);
    }
    InvalidCell.Drawer = nullptr;
    for (int i=0; i<TileDrawers.Count(); ++i) delete TileDrawers[i];
    TileDrawers.Clear();
    Tile::Clear_Z_Shapes();
    CHECK(Tile::CellShadowShapes == nullptr);
    for (auto* shape : SlopeZShapes) CHECK(shape == nullptr);
    Tile::Clear_Z_Shapes();
    CHECK(AbstractTypes.Count() == original);
    AlphaBuffer = nullptr;
    DepthBuffer = nullptr;
    LogicalSurface = nullptr;
    Rule = nullptr;
    Scen = nullptr;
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
        DSurface target(161,91,true);
        check_control(target);
        VisibleSurface = nullptr;
    }
    PaletteSurface = nullptr;
    Reset_Video_Mode();
    DestroyWindow(MainWindow);
    Keyboard = nullptr;
    ra2::window::shutdown();
    std::puts("Theater reload, IsoMapPack5 tile fixups, land, ramp, tactical view and cleanup OK");
}
