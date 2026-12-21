// SPDX-License-Identifier: GPL-3.0-or-later
#include "tiles.h"
#include "../../simulation/units/encounter.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include "always.h"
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
using namespace ra2::tiles;
constexpr unsigned red = 0xf800, green = 0x07e0, blue = 0x001f, untouched = 0x1234;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "tile test %d: %s\n", __LINE__, #expr); \
    std::abort(); } } while (false)

void test_catalog()
{
    CHECK(!VisibleSurface && !LogicalSurface);
    const int count = AbstractTypes.Count();
    TerrainCatalog snow("SNOW");
    CHECK(snow.valid());
    auto road = snow.lookup(0,0);
    CHECK(road && road->land == LAND_ROAD && road->ramp == 3 && road->height == 5);
    auto rock = snow.lookup(0,1);
    auto rough = snow.lookup(0,2);
    CHECK(rock && rock->land == LAND_ROCK && rock->subtile == 1);
    CHECK(rough && rough->land == LAND_ROUGH && rough->subtile == 2);
    CHECK(!snow.lookup(1,0) && !snow.lookup(1,1) && !snow.lookup(2,0));
    TerrainCatalog ground("temperate");
    CHECK(ground.valid() && !ground.lookup(0,1) && !ground.lookup(-1,0));
    auto water = ground.lookup(2,0);
    CHECK(water && water->land == LAND_WATER && water->resolved_id == 3);
    auto empty = ground.lookup(ISOTILE_NONE,5);
    CHECK(empty && empty->land == LAND_CLEAR && empty->resolved_id == 0 && empty->subtile == 0);
    CHECK(!TerrainCatalog("missing").lookup(0,0) && !TerrainCatalog("urban").valid());
    CHECK(AbstractTypes.Count() == count && !IsometricTileTypes.Count());
}

void test_tiles(DSurface& target)
{
    const auto previous = TacticalRect;
    const auto refs = AlphaLightingRemapClass::AlphaLightingRemaps.Count();
    CHECK(!AlphaBuffer && !DepthBuffer);
    CHECK(!Renderer(target,"DESERT").valid());
    CHECK(!Renderer(target,"").valid());
    CHECK(theater_archives("test").empty());
    CHECK((theater_archives("snow") == std::vector<std::string>{
        "SNOWMD.MIX","SNOW.MIX","SNO.MIX","ISOSNOMD.MIX","ISOSNOW.MIX"}));
    CHECK((theater_archives("newurban") == std::vector<std::string>{
        "URBANN.MIX","UBN.MIX","ISOUBNMD.MIX","ISOUBN.MIX"}));
    CHECK(project(4,3,2).x == 30 && project(4,3,2).y == 75);

    // Check the engine's view of the record against Python's on-disk layout.
    {
        IsometricTileTypeClass tile(ISOTILE_CLEAR,0,0,"Test",true);
        std::strcpy(tile.Filename,"Lake01.TEM");
        CHECK(tile.Load_Tile_Data() == 972 && tile.Land_Type(0) == LAND_WATER);
        const auto* set = static_cast<const IsoTileSet*>(tile.Get_Image_Data());
        CHECK(set && set->Get_Highest_Height() == 5);
        CHECK(tile.Preview_Tile_Color(0,0,false) == 0x4000);
        CHECK(tile.Preview_Tile_Color(0,0,true) == 0x0200);
    }

    auto pixel = [&](int x, int y) { return unsigned(target.Get_Pixel(Point2D(x,y))); };
    {
        Renderer renderer(target,"temperate");
        CHECK(renderer.valid());
        CHECK(target.Fill(untouched));
        renderer.begin_frame();
        CHECK(target.Lock());
        CHECK(renderer.draw(0,0,25,15));
        CHECK(target.Unlock());
        int count = 0;
        for (int y = 0; y < target.Get_Height(); ++y) {
            int row = std::max(0,15-std::abs(y-29));
            for (int x = 0; x < target.Get_Width(); ++x) {
                bool inside = x >= 55-2*row && x < 55+2*row;
                CHECK(pixel(x,y) == (inside ? red : untouched));
                if (inside) ++count;
            }
        }
        CHECK(count == 900);
        CHECK(!renderer.draw(0,1,0,0));
        CHECK(!renderer.draw(0,3,0,0));
        CHECK(!renderer.draw(0,-1,0,0));
        CHECK(!renderer.draw(8,0,0,0));
        CHECK(renderer.draw(0,2,25,15));
        CHECK(pixel(54,29) == green);
        // LastTilesInSet moves old index 2 past a newly inserted third tile.
        CHECK(renderer.draw(2,0,25,15));
        CHECK(pixel(54,29) == blue);
        CHECK(renderer.draw(ISOTILE_NONE,0,25,15));
        CHECK(pixel(54,29) == red);
        CHECK(renderer.draw(0,0,25,15,0,0));
        CHECK(pixel(54,29) == 0);

        CHECK(!renderer.set_clip(-1,0,10,10));
        CHECK(renderer.set_clip(40,19,24,12));
        CHECK(target.Fill(untouched));
        CHECK(renderer.draw(0,0,25,15));
        CHECK(pixel(55,19) == red && pixel(55,18) == untouched);
        CHECK(pixel(40,29) == red && pixel(39,29) == untouched);
        CHECK(pixel(63,30) == red && pixel(64,30) == untouched);
        CHECK(pixel(55,31) == untouched);
        CHECK(renderer.set_clip(0,0,target.Get_Width(),target.Get_Height()));
        CHECK(renderer.draw(0,0,-30,-14));
        CHECK(pixel(0,0) == red);
        CHECK(renderer.draw(0,2,target.Get_Width()-30,target.Get_Height()-15));
        CHECK(pixel(target.Get_Width()-1,target.Get_Height()-1) == green);

        CHECK(renderer.load(3,"raised.tmp"));
        CHECK(target.Fill(untouched));
        CHECK(renderer.draw(1,0,25,15));
        CHECK(renderer.draw(3,0,25,15));
        CHECK(pixel(54,29) == red); // Base of the raised tile is behind the red one.
        CHECK(pixel(51,13) == blue && pixel(52,13) == untouched && pixel(53,13) == green);
        renderer.begin_frame();
        CHECK(renderer.draw(3,0,25,15));
        CHECK(pixel(54,29) == green);
        CHECK(renderer.load(5,"wide.tmp"));
        CHECK(renderer.draw(5,1,25,15));
        CHECK(pixel(54,29) == blue);
        CHECK(renderer.load(4,"flat.tmp"));
        CHECK(renderer.draw(4,0,25,target.Get_Height()));
        CHECK(pixel(51,target.Get_Height()-1) == blue);
        CHECK(!AlphaBuffer && !DepthBuffer && TacticalRect == previous);
    }

    {
        Renderer::Palette palette{};
        palette[3] = 63;
        Renderer renderer(target,palette);
        CHECK(renderer.valid());
        CHECK(renderer.load(0,"ground01.tem"));
        for (auto name : {"missing.tem","short.tmp","shortz.tmp","shortx.tmp","badsize.tmp"})
            CHECK(!renderer.load(0,name));
        CHECK(renderer.draw(0,0,25,15));
        CHECK(pixel(54,29) == red);
        CHECK(renderer.load(1,"offset.tmp"));
        CHECK(!renderer.draw(1,0,0,0));
    }
    CHECK(AlphaLightingRemapClass::AlphaLightingRemaps.Count() == refs);
}
// Render a complete map viewport through the original camera, map iterator
// and cells. One different subtile must move by 30 x 15 as the camera pans.
void test_tactical(DSurface& target)
{
    RulesClass rules;
    ScenarioClass scenario;
    Rule = &rules;
    Scen = &scenario;
    Tactical camera;
    PaletteClass palette;
    palette[1] = RGBClass(252,0,0);
    palette[2] = RGBClass(0,252,0);
    LightConvertClass drawer(palette,palette,target,1000,1000,1000,true);
    IsometricTileTypeClass tile(ISOTILE_CLEAR,0,0,"Test",false);
    std::strcpy(tile.Filename,"ground01.tem");
    CHECK(tile.Load_Tile_Data() && IsometricTileTypes.Count() == 1);
    Map.MapClass::One_Time();
    Map.MapClass::Set_Map_Dimensions(Rect(0,0,24,20),true,0,false);
    Map.MapClass::Set_Local_Dimensions(Rect(2,2,20,12));
    ABuffer alpha(target.Get_Rect());
    ZBuffer depth(target.Get_Rect());
    AlphaBuffer = &alpha;
    DepthBuffer = &depth;
    LogicalSurface = &target;
    const auto previous = TacticalRect;
    TacticalRect = target.Get_Rect();
    Map.Reset_Iterator();
    while (auto* cell = Map.Iterate()) {
        cell->ITType = ISOTILE_CLEAR;
        cell->SubTile = 0;
        cell->Init_Drawer(&drawer);
    }
    Cell center(20,20);
    auto& cell = Map[center];
    cell.SubTile = 2;
    camera.TacPixelX = -80;
    camera.TacPixelY = 570;
    auto render = [&](int left, int top) {
        CHECK(target.Fill(untouched));
        camera.Draw_Tiles(TacticalRect,TacticalRect);
        auto bounds = cell.Cell_Render_Rect();
        CHECK(bounds == Rect(left,top,60,30));
        int marked = 0;
        for (int y = 0; y < target.Get_Height(); ++y) {
            for (int x = 0; x < target.Get_Width(); ++x) {
                unsigned color = target.Get_Pixel(Point2D(x,y));
                CHECK(color == red || color == green);
                if (color == green) {
                    CHECK(bounds.Is_Point_Within(Point2D(x,y)));
                    ++marked;
                }
            }
        }
        CHECK(marked == 900);
    };
    render(50,30);
    camera.TacPixelX += 30;
    camera.TacPixelY += 15;
    render(20,15);
    Map.Free_Cells();
    Map.Shutdown();
    Map.Array.Clear();
    TacticalRect = previous;
    AlphaBuffer = nullptr;
    DepthBuffer = nullptr;
    LogicalSurface = nullptr;
    Rule = nullptr;
    Scen = nullptr;
}

void test_live_world(DSurface& target)
{
    namespace game = ra2::simulation::encounter;
    game::State state;
    CHECK(game::open(state));
    auto run = [&](TacticalView* viewer) {
        std::vector<double> trace;
        CHECK(game::attack(state));
        while (state.result == game::Outcome::running && state.frame < 600) {
            if (viewer) {
                CHECK(viewer->draw(80,-355));
                CHECK(!IsometricTileTypes.Count() && !AlphaBuffer && !DepthBuffer);
            }
            CHECK(game::step(state));
            for (auto* unit : {&state.vehicle,&state.infantry}) {
                trace.push_back(unit->position.x);
                trace.push_back(unit->position.y);
                trace.push_back(unit->health);
                trace.push_back(unit->targeting);
            }
            trace.push_back(state.shots.size());
            for (auto& shot : state.shots) {
                trace.push_back(shot.x);
                trace.push_back(shot.y);
                trace.push_back(shot.altitude);
            }
        }
        CHECK(state.result == game::Outcome::vehicle);
        return trace;
    };
    auto reference = run(nullptr);
    CHECK(game::reset(state));
    int original = AbstractTypes.Count();
    auto* camera = TacticalMap;
    Map.Reset_Iterator();
    auto* first = Map.Iterate();
    auto* next = Map.IterCell;
    auto* drawer = first->Drawer;
    auto brightness = first->TileBrightness;
    auto screen = LogicalSurface;
    auto bounds = TacticalRect;
    int x = camera->TacPixelX, y = camera->TacPixelY;
    {
        TacticalView test(target,nullptr,2,2,156,86,10);
        CHECK(test.valid() && target.Fill(untouched));
        CHECK(target.Lock() && test.draw(80,-355) && target.Unlock());
        CHECK(target.Get_Pixel(Point2D(1,4)) == untouched);
        auto shade = target.Get_Pixel(Point2D(80,45));
        CHECK(shade != untouched && shade != 0 && shade != red);
        CHECK(camera == TacticalMap && x == camera->TacPixelX && y == camera->TacPixelY);
        CHECK(Map.IterCell == next && first->Drawer == drawer && first->TileBrightness == brightness);
        CHECK(LogicalSurface == screen && TacticalRect == bounds);
        CHECK(AbstractTypes.Count() == original && run(&test) == reference);
        CHECK(game::reset(state));
        CHECK(test.draw(80,-355));
    }
    {
        TacticalView view(target,"TEMPERATE",0,0,160,90,10);
        CHECK(view.valid() && view.draw(80,-355));
        // The encounter's cell lighting changes intensity, but the local
        // red tile must remain red under the original light converter.
        auto value = target.Get_Pixel(Point2D(80,45));
        CHECK(value && (value & red) == value);
        CHECK(AbstractTypes.Count() == original && run(&view) == reference);
    }
    CHECK(AbstractTypes.Count() == original);
    game::close();
}
} // namespace

int main()
{
    ra2::EngineComponents components;
    CHECK(components && ra2::platform::set_game_directory("."));
    CD::Set_Required_Disk(DISK_LOCAL);
    test_catalog();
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
        test_tiles(target);
        test_tactical(target);
        test_live_world(target);
        VisibleSurface = nullptr;
    }
    PaletteSurface = nullptr;
    Reset_Video_Mode();
    DestroyWindow(MainWindow);
    Keyboard = nullptr;
    ra2::window::shutdown();
    std::puts("TMP: 900 pixels, subtiles, clipping, light, depth, extensions, tactical pan, combat trace OK");
}
