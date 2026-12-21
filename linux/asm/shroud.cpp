// SPDX-License-Identifier: GPL-3.0-or-later
// C++ translation of the YR CellClass method in src/ra2asm/cell.asm.
// Use the Linux C++ declarations for the class members and return types.
#define INCLUDE_COM
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "cell.h"
#include "_rect.h"
#include "abuffer.h"
#include "filesystem.h"
#include "msanim.h"
#include "scenario.h"
#include "shroud.h"

// Defined in src/cell.cpp and shared with the game's asset cache.
extern "C" {
extern bool CellShroudShapesLoaded;
extern SHPStruct const *CellShadowShapes;
extern SHPStruct const *CellFogShapes;
}

void CellClass::Draw_Shroud_Or_Fog_Shape(Point2D const &point, Rect const &clip, int index)
{
    if (!CellShroudShapesLoaded) {
        CellShroudShapesLoaded = true;
        CellShadowShapes = static_cast<SHPStruct const *>(FileSystem::LoadFile("SHROUD.SHP", false));
        CellFogShapes = static_cast<SHPStruct const *>(FileSystem::LoadFile("FOG.SHP", false));
    }

    SHPStruct const *shapes = Scen->Special.IsFogOfWar ? CellFogShapes : CellShadowShapes;
    if (!shapes || !AlphaBuffer || index < 0 || index >= shapes->Get_Count())
        return;
    Rect const frame = shapes->GetFrameBounds(index);
    ra2::raster::draw_shroud(*AlphaBuffer, TacticalRect.Y, point, clip, frame, shapes->GetPixels(index));
}
