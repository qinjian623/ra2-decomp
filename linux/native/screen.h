// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <memory>
#include "pixels.h"
#include "always.h"
#include "_surface.h"
#include "_rect.h"
#include "dsurface.h"
#include "winstub.h"

namespace ra2::game {
// A native primary surface with a software RGB565 frame. Only one instance
// may own the original engine's DirectDraw globals at any given time.
class Screen {
    std::unique_ptr<DSurface> primary, back;
public:
    Screen(int width, int height)
    {
        Prep_Direct_Draw();
        if (!DirectDrawObject || !Set_Video_Mode(MainWindow, width, height, 16)) return;
        primary.reset(DSurface::Create_Primary());
        if (!primary || primary->Bytes_Per_Pixel() != 2) return;
        back = std::make_unique<DSurface>(width, height, true);
        VisibleSurface = primary.get();
        VisibleRect = Rect(0, 0, width, height);
    }
    ~Screen()
    {
        VisibleSurface = nullptr;
        back.reset();
        primary.reset();
        PaletteSurface = nullptr;
        Reset_Video_Mode();
    }
    DSurface* frame() const { return back.get(); }
    template<class Render>
    bool draw(Render render)
    {
        if (!back) return false;
        auto* pixels = static_cast<ra2::pixels::Color*>(back->Lock());
        if (!pixels) return false;
        render(ra2::pixels::Canvas{pixels, back->Stride()/2, back->Get_Width(), back->Get_Height()});
        if (!back->Unlock() ||
            !primary->Blit_From(primary->Get_Rect(), *back, back->Get_Rect(), false, false)) return false;
        Wait_Blit();
        return true;
    }
};
} // namespace ra2::game
