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
#ifdef __APPLE__
#include "terrain/terrain.h"
#endif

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
    const auto* pixels = shapes->GetPixels(index);
#ifdef __APPLE__
    const Rect visible = Intersect(frame + point, clip);
    if (!pixels || !visible.Is_Valid()) return;
    ra2::gpu::DrawLock lock;
    ra2::gpu::Verify verify;
    auto first = AlphaBuffer->Get_Buffer_Offset(Point2D(visible.X, visible.Y - TacticalRect.Y));
    auto source = pixels + (visible.Y - point.Y - frame.Y) * frame.Width + visible.X - point.X - frame.X;
    if (ra2::gpu::terrain::submitted(ra2::gpu::terrain::apply_mask(
            ra2::gpu::terrain::Mask::shroud,
            ra2::gpu::terrain::ring(AlphaBuffer, reinterpret_cast<unsigned short*>(first)),
            visible.Width, visible.Height, source, frame.Width))) return;
#endif
    ra2::raster::draw_shroud(*AlphaBuffer, TacticalRect.Y, point, clip, frame, pixels);
}
