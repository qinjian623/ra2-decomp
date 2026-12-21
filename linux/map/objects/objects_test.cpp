// SPDX-License-Identifier: GPL-3.0-or-later
#include "objects.h"
#include "../tiles/tiles.h"
#include "../../native/game_archive.h"
#include "../../native/landscape.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>
#include "always.h"
#include "_rules.h"
#include "_surface.h"
#include "cd.h"
#include "components.h"
#include "dsurface.h"
#include "game_directory.h"
#include "globals.h"
#include "field_scenery.h"
#include "infantry_frames.h"
#include "keyboard.h"
#include "rules.h"
#include "scenario.h"
#include "unittype.h"
#include "vector.h"
#include "window.h"
#include "winstub.h"

extern bool WindowedMode;
extern KeyboardClass* Keyboard;

namespace {
using namespace ra2::objects;
constexpr unsigned short red = 0xf800, green = 0x07e0, blue = 0x001f, untouched = 0x1234;
#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "object test %d: %s\n", __LINE__, #expr); \
    std::abort(); } } while (false)


void check_infantry_frames()
{
    CCINIClass config;
    InfantryFrames frames;
    CHECK(!frames.read(config,"Radio",0));
    CHECK(frames.read(config,"Radio",1));
    CHECK(frames.at(DO_NOTHING,0,42,1,2,15) == 0);
    CHECK(!frames.read(config,"Radio",4));
    CHECK(frames.read(config,"Radio",8));
    for (int dir = 0; dir < 32; ++dir)
        CHECK(frames.at(DO_STAND_READY,dir,0,1,0,0) == InfantryClass::HumanShape[dir]);

    CHECK(config.Put_String("Radio","Sequence","Sample"));
    CHECK(config.Put_String("Sample","Ready","4, 2"));
    CHECK(config.Put_String("Sample","Walk","8, 3, 4, NW"));
    CHECK(config.Put_String("Sample","FireUp","40,1,0"));
    CHECK(config.Put_String("Sample","Crawl","0,0,1"));
    CHECK(frames.read(config,"Radio",41));
    CHECK(frames.at(DO_NOTHING,0,3,2,0,0) == 5);
    CHECK(frames.at(DO_WALK,0,2,3,3,42) == 38);
    CHECK(frames.at(DO_WALK,26,2,3,3,42) == 10);
    CHECK(frames.at(DO_WALK,0,0,1,3,6) == 38);
    CHECK(frames.at(DO_WALK,0,0,1,3,9) == 36);
    CHECK(frames.at(DO_FIRE_WEAPON,10,4,1,3,8) == 40);
    CHECK(frames.at(DO_CRAWL,0,0,1,0,0) == -1);
    CHECK(frames.at(DO_COUNT,0,0,1,0,0) == -1);
    CHECK(frames.at(DO_WALK,-1,1,1,1,1) == -1);
    CHECK(frames.at(DO_WALK,32,1,1,1,1) == -1);
    CHECK(frames.at(DO_WALK,0,-1,1,1,1) == -1);
    // A sequence reaching into the second half would display shadow masks
    // as soldiers. Reject it for all directions, retaining valid actions.
    CHECK(frames.read(config,"Radio",38));
    CHECK(frames.at(DO_WALK,26,0,1,0,0) == -1);
    CHECK(frames.at(DO_STAND_READY,0,0,1,0,0) == 4);
    CHECK(frames.at(DO_FIRE_WEAPON,10,0,1,0,0) == -1);
}

void check_objects(DSurface& target)
{
    check_infantry_frames();
    // An occupied two-state shelter reuses the intact or damaged image,
    // including its own shadow flag. Four-state artwork keeps all states.
    SceneryImage house{nullptr, nullptr, 2, {true, false}, true};
    CHECK(house.frame(2) == 0 && house.shadows[house.frame(2)]);
    CHECK(house.frame(3) == 1 && !house.shadows[house.frame(3)]);
    house.frames = 4;
    house.shadows[3] = true;
    CHECK(house.frame(2) == 2 && !house.shadows[house.frame(2)]);
    CHECK(house.frame(3) == 3 && house.shadows[house.frame(3)]);
    SceneryImage tree{nullptr, nullptr, 1, {}, false};
    CHECK(tree.frame(1) == 0 && !tree.shadows[tree.frame(1)]);
    using namespace ra2;
    game::Packages packages;
    packages.mount_core();
    for (auto& name : tiles::theater_archives("TEMPERATE"))
        packages.optional(name.c_str());
    auto map = game::load_landscape("objects.yrm");
    CHECK(map.local_x == 2 && map.local_y == 2 && map.local_width == 20 && map.local_height == 12);
    CHECK(map.objects.size() == 6 && map.ignored_objects == 3);
    CHECK(map.objects[2].kind == game::MapObject::structure && map.objects[2].owner == "Neutral");
    CHECK(map.overlays == 1);
    auto marker = std::find_if(map.tiles.begin(),map.tiles.end(),[](const auto& tile) {
        return tile.overlay >= 0;
    });
    CHECK(marker != map.tiles.end() && marker->overlay == 3 && marker->overlay_data == 7);
    int original = AbstractTypes.Count();
    CHECK(target.Fill(untouched));
    auto pixel = [&](int x, int y) { return target.Get_Pixel(Point2D(x,y)); };
    auto* old = LogicalSurface;
    {
        Renderer art(target,map,4,4,212,172);
        CHECK(art.valid() && art.animated() && art.has_overlay(*marker));
        CHECK(AbstractTypes.Count() == original && !OverlayTypes.Count());
        CHECK(target.Lock() && art.draw(200,-380) == 5 && target.Unlock());
        CHECK(pixel(50,10) == red);
        CHECK(pixel(80,100) == green);
        CHECK(pixel(78,100) == untouched);
        CHECK(pixel(110,115) == blue);
        CHECK(pixel(140,115) == green);
        CHECK(pixel(145,108) == (green | blue));
        CHECK(pixel(170,130) == (green | blue));
        CHECK(pixel(175,123) == blue);
        CHECK(pixel(200,145) == untouched);
        CHECK(pixel(200,160) == untouched);
        CHECK(art.draw(200,-380,1) == 5);
        CHECK(pixel(145,108) == green && pixel(175,123) == blue && pixel(80,100) == green);
        CHECK(art.draw(200,-380,2) == 5);
        CHECK(pixel(145,108) == (green | blue) && pixel(175,123) == green && pixel(80,100) == blue);
        CHECK(art.draw(200,-380,4) == 5 && pixel(175,123) == (green | blue));
        CHECK(art.draw(200,-380,6) == 5 && pixel(175,123) == green);
        CHECK(art.draw(200,-380,0) == 5 && pixel(175,123) == blue);
        CHECK(target.Fill(untouched));
        CHECK(art.draw(124,-476) > 0);
        CHECK(pixel(4,4) == green);
        CHECK(pixel(3,4) == untouched && pixel(4,3) == untouched);
        CHECK(art.draw(800,800) == 0 && LogicalSurface == old);
    }
    {
        auto army = game::load_landscape("army.yrm");
        CHECK(army.objects.size() == 5 && army.ignored_objects == 1);
        const auto& vehicle = army.objects[0];
        const auto& soldier = army.objects[3];
        const auto& aircraft = army.objects[4];
        CHECK(vehicle.kind == game::MapObject::unit && vehicle.strength == 192 &&
              vehicle.owner == "Orange" && vehicle.owner_color == "Warm" && vehicle.facing == 64 && !vehicle.on_bridge);
        CHECK(soldier.kind == game::MapObject::infantry && soldier.subcell == 2 && soldier.on_bridge &&
              soldier.owner == "Blue" && soldier.facing == 64 && soldier.mission == "Guard Area");
        CHECK(aircraft.kind == game::MapObject::aircraft && aircraft.facing == 128 && aircraft.mission == "Guard");
        Renderer art(target,army,4,4,212,172);
        CHECK(art.valid() && art.animated() && target.Fill(untouched));
        CHECK(art.draw(200,-380) == 5);
        CHECK((pixel(110,85) & red) > 0xe000 && (pixel(110,85) & green) < 0x300);
        CHECK(pixel(118,85) == green); // 48 leptons forward
        CHECK((pixel(140,70) & green) > 0x600 && (pixel(140,70) & red) < 0x6000);
        CHECK(pixel(140,100) == pixel(140,70)); // SHP and VXL use the same house palette.
        CHECK(pixel(185,55) == blue);
        CHECK(pixel(200,130) == blue);
        const auto first = pixel(110,85);
        CHECK(target.Fill(untouched) && art.draw(200,-380,1) == 5 && pixel(110,85) == first);
        CHECK(pixel(200,130) != blue);
        CHECK(target.Fill(untouched) && art.draw(200,-380,2) == 5 && pixel(110,85) == untouched);
        CHECK(pixel(140,100) == green);
        CHECK(target.Fill(untouched) && art.draw(200,-380,4) == 5 && pixel(110,85) == first);
        CHECK(target.Fill(untouched) && art.draw(200,-380,4,false) == 0);
        CHECK(!art.draw_mobile(army.objects.size(),50,20,{}));
        CHECK(AbstractTypes.Count() == original && !UnitTypes.Count());
        RulesClass rules;
        ScenarioClass scenario;
        UnitTypeClass existing("Live");
        auto previous_frame = Frame;
        Rule = &rules;
        Scen = &scenario;
        Frame = 728;
        auto id = Scen->UniqueID;
        CHECK(!Renderer(target,army,4,4,212,172).valid());
        CHECK(art.draw_mobile(3,80,70,{0,64,true}) && pixel(80,70) == (green | blue));
        CHECK(art.draw_mobile(3,80,70,{3,64,true}) && pixel(80,70) == green);
        CHECK(art.draw_mobile(3,80,70,{3,0,true}) && pixel(80,70) == (green | blue));
        CHECK(art.draw_mobile(0,50,20,{1,64,true}) && pixel(50,20) == untouched);
        CHECK(art.draw_mobile(0,50,20,{1,64,true,0}) && pixel(50,20) == first);
        CHECK(LogicalSurface == old && Frame == 728 && Rule == &rules && Scen == &scenario);
        CHECK(Scen->UniqueID == id && UnitTypes.Count() == 1 && UnitTypes[0] == &existing);
        Scen = nullptr;
        Rule = nullptr;
        Frame = previous_frame;
    }
    {
        game::Landscape variants;
        variants.theater = "TEMPERATE";
        variants.tiles = {
            {{3,2},0,0,0,true,24,0}, {{2,3},0,0,0,true,25,9},
            {{2,2},0,0,0,true,102,0}, {{3,3},1,0,0,true,102,0}
        };
        variants.overlays = variants.tiles.size();
        tiles::Renderer tileset(target,variants.theater.c_str());
        CHECK(tileset.valid() && tileset.ramp(0,0) == 0 && tileset.ramp(1,0) == 1);
        Renderer art(target,variants,0,0,220,180,&tileset);
        CHECK(target.Fill(untouched) && art.valid() && !art.animated() && art.draw(80,-30) == 4);
        CHECK(pixel(110,29) == blue && pixel(50,14) == green);
        CHECK(pixel(80,18) == (green | blue) && pixel(80,48) == blue);
    }
    CHECK(AbstractTypes.Count() == original);
    CHECK(!OverlayTypes.Count() && !TerrainTypes.Count() && !BuildingTypes.Count() && !SmudgeTypes.Count());
    CHECK(!UnitTypes.Count() && !InfantryTypes.Count() && !AircraftTypes.Count());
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
        DSurface target(220,180,true);
        check_objects(target);
        check_objects(target);
        VisibleSurface = nullptr;
    }
    PaletteSurface = nullptr;
    Reset_Video_Mode();
    DestroyWindow(MainWindow);
    Keyboard = nullptr;
    ra2::window::shutdown();
    std::puts("Map structures, trees, overlays, smudges, infantry, vehicles, aircraft and cleanup OK");
}
