// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise both file ownership modes with a tiny two-frame image.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <unistd.h>

#include "game_directory.h"
#include "always.h"
#include "builtype.h"
#include "filesystem.h"
#include "mixfile.h"
#include "msanim.h"
#include "msengine.h"
#include "progress.h"
#include "shapebtn.h"
#include "shapeset.h"
#include "smudtype.h"

extern bool SurfacesRestored;
extern void* CommandButtonShapes[25];
extern bool CommandButtonShapeAllocated[25];
void __fastcall Free_Button_Shape(int);
void __cdecl Free_Button_Shapes();
void __cdecl Load_Button_Shapes();

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "art check %d: %s\n", __LINE__, #expr); \
    return 1; } } while (false)

namespace {
constexpr char name[] = "Button00.SHP";
// 2x1 canvas with a 1x1 tile moving one pixel to the right.
constexpr unsigned char image[] = {
    0,0, 2,0, 1,0, 2,0,
    0,0, 0,0, 1,0, 1,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 56,0,0,0,
    1,0, 0,0, 1,0, 1,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 57,0,0,0,
    4,7
};

char* copy()
{
    auto* data = new char[sizeof(image)];
    std::memcpy(data, image, sizeof(image));
    return data;
}

int exercise()
{
    auto* out = std::fopen(name, "wb");
    CHECK(out && std::fwrite(image, 1, sizeof(image), out) == sizeof(image));
    CHECK(std::fclose(out) == 0);
    bool owned = true;
    auto* cached = static_cast<SHPStruct*>(FileSystem::LoadWholeFileEx(name, owned));
    CHECK(cached && !owned);
    CHECK(cached->Get_Count() == 2);
    const auto* shape = reinterpret_cast<const ShapeSet*>(cached);
    for (int pass = 0; pass < 2; ++pass) {
        ShapeButtonClass button;
        CHECK(!button.Get_Shape_Data());
        button.Set_Shape(reinterpret_cast<const ShapeSet*>(copy()));
        button.SetLoadedStatus(true);
        button.Set_Shape(shape);
        CHECK(button.Get_Shape_Data() == shape);
        button.ClearShape();
        button.ClearShape();
        CHECK(!button.Get_Shape_Data());

        ProgressScreenClass progress;
        progress.Buffer = copy();
        progress.BufferOwned = true;
        progress.Free_Buffer();
        CHECK(!progress.Buffer && !progress.BufferOwned);
        progress.Buffer = cached;
        progress.Free_Buffer();
        CHECK(!progress.Buffer && !progress.BufferOwned);

        CommandButtonShapes[0] = copy();
        CommandButtonShapeAllocated[0] = true;
        Load_Button_Shapes();
        CHECK(CommandButtonShapes[0] == cached && !CommandButtonShapeAllocated[0]);
        Free_Button_Shape(0);
        CommandButtonShapes[1] = copy();
        CommandButtonShapeAllocated[1] = true;
        Free_Button_Shapes();
        Free_Button_Shapes();
        CHECK(!CommandButtonShapes[0] && !CommandButtonShapes[1] && !CommandButtonShapeAllocated[1]);

        SmudgeTypeClass mark("TESTMARK");
        mark.ImageData = pass ? static_cast<void*>(copy()) : cached;
        mark.ImageAllocated = pass != 0;
        BuildingTypeClass building("TESTHUT");
        building.IsFreeBuildup = true;
        building.BuildupData = cached;
        building.BuildupLoaded = false;
        building.Free_Buildup_Data();
        CHECK(building.BuildupData == cached);
        building.BuildupData = copy();
        building.BuildupLoaded = true;
        building.Free_Buildup_Data();
        CHECK(!building.BuildupData && !building.BuildupLoaded);
        building.BibShape = reinterpret_cast<const ShapeSet*>(copy());
        building.BibShapeLoaded = true;
        building.DeployingAnim = shape;
        building.DeployingAnimLoaded = false;
        building.RoofDeployingAnim = reinterpret_cast<const ShapeSet*>(copy());
        building.RoofDeployingAnimLoaded = true;
    }

    CHECK(FileSystem::LoadWholeFileEx(name, owned) == cached && !owned);
    CHECK(cached->Get_Data(1) && cached->Get_Data(1)[0] == 7);
    MSShapeAnim anim(name, 2, 5, nullptr, 1);
    CHECK(anim.Get_Rect() == Rect(2, 5, 1, 1));
    anim.Set_Frame(20);
    CHECK(anim.Get_Rect() == Rect(3, 5, 1, 1));
    MSShapeAnim missing("Absent.SHP", 0, 0, nullptr, 1);
    MSFadeAnim fade("Absent.SHP", 0, 0, nullptr, 1, SHAPE_NORMAL, nullptr);
    MSOverlayAnim overlay("Absent.SHP", 0, 0, nullptr, 1, nullptr);
    missing.Set_Frame(10);
    missing.Set_Start_Frame(1);
    missing.Set_Stop_Frame(2);
    for (MSAnim* empty : {static_cast<MSAnim*>(&missing), static_cast<MSAnim*>(&fade),
                          static_cast<MSAnim*>(&overlay)}) {
        Rect rect(1, 1, 3, 4);
        CHECK(!empty->Get_Rect().Is_Valid());
        empty->Redraw(nullptr);
        empty->Restore(rect);
        CHECK(empty->Advance(nullptr, rect) && !rect.Is_Valid());
    }
    CHECK(overlay.Has_Finished());

    // A truncated frame table must not be drawn or outlive a complete image
    // sharing the scratch buffer. Both bad animations finish on the same tick.
    out = std::fopen("Short.SHP", "wb");
    CHECK(out && std::fwrite(image, 1, 12, out) == 12 && std::fclose(out) == 0);
    auto* short_file = static_cast<SHPStruct*>(FileSystem::LoadWholeFileEx("Short.SHP", owned));
    CHECK(short_file && !owned && !short_file->Get_Count());
    CHECK(!short_file->GetData() && !short_file->Get_Data(1));
    MSEngine engine;
    SurfacesRestored = false;
    CHECK(engine.Add_Animation(new MSShapeAnim("Short.SHP", 0, 0, nullptr, 1)) == 0);
    CHECK(engine.Add_Animation(new MSShapeAnim("Absent.SHP", 0, 0, nullptr, 1)) == 1);
    engine.Wait_Delay(0);
    engine.Advance(nullptr);
    CHECK(!engine.Get_Anims()->Count());
    return 0;
}
}

int main()
{
    char dir[] = "/tmp/ra2-art.XXXXXX";
    CHECK(mkdtemp(dir) && ra2::platform::set_game_directory(dir));
    int result = exercise();
    SHPUnloadAll();
    SHPFreeAll();
    MixFileClass::DestroyCache();
    std::remove(name);
    std::remove("Short.SHP");
    CHECK(ra2::platform::set_game_directory("/") && rmdir(dir) == 0);
    return result;
}
