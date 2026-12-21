// SPDX-License-Identifier: GPL-3.0-or-later
#include "ra2_ddraw.h"
#include <memory>
#include "always.h"
#include "_surface.h"
#include "rect.h"
#include "dsurface.h"

extern bool GameInFocus;
namespace
{
// The display test runs before game startup, without loading any assets.
struct TestMode {
    bool windowed = WindowedMode;
    bool focused = GameInFocus;
    ~TestMode()
    {
        PaletteSurface = nullptr;
        Reset_Video_Mode();
        WindowedMode = windowed;
        GameInFocus = focused;
    }
};

bool draw_card(DSurface& image)
{
    const int w = image.Get_Width(), h = image.Get_Height();
    constexpr int white = 0xffff;
    constexpr int bars[] = {white, 0xffe0, 0x07ff, 0x07e0, 0xf81f, 0xf800, 0x001f, 0};
    if (!image.Fill(0)) return false;
    const int band = h * 2 / 3;
    for (int i = 0; i < 8; ++i) {
        const int left = w * i / 8;
        Rect area(left, 0, w * (i + 1) / 8 - left, band);
        if (!image.Fill_Rect(area, bars[i]) || image.Get_Pixel(Point2D(left, 0)) != bars[i]) return false;
    }
    // The lower bands exercise both a nested pixel lock and XSurface's
    // original drawing primitives on the memory returned by DirectDraw.
    if (!image.Lock()) return false;
    const int top = h * 5 / 6;
    bool ok = true;
    for (int x = 0; x < w; ++x) {
        const int v = (x * 255) / (w - 1);
        int gray = DSurface::Build_Hicolor_Pixel(v, v, v);
        ok = ok && image.Draw_Line(Point2D(x, band), Point2D(x, top - 1), gray);
    }
    const int block = (h - top) / 4;
    for (int y = top; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (((y - top) / block + x / block) % 2) ok = ok && image.Put_Pixel(Point2D(x, y), white);
    ok = ok && image.Draw_Rect(Rect(1, 1, w - 2, h - 2), white);
    if (!image.Unlock()) return false;
    return ok && image.Get_Pixel(Point2D(block, top)) == white &&
           image.Get_Pixel(Point2D(w - 1, band)) == white;
}
} // namespace

extern "C" int ra2_test_dsurface()
{
    if (DirectDrawObject || !MainWindow) return 1;
    TestMode mode;
    GameInFocus = WindowedMode = true;
    Prep_Direct_Draw();
    DDSURFACEDESC display{};
    display.dwSize = sizeof(display);
    if (!DirectDrawObject || DirectDrawObject->GetDisplayMode(&display) != DD_OK) return 2;
    const int w = display.dwWidth, h = display.dwHeight;
    if (w < 320 || h < 200 || !Set_Video_Mode(MainWindow, w, h, 16)) return 3;
    if (!DSurface::AllowHWFill || !DSurface::OverlappedVideoBlits) return 4;
    std::unique_ptr<DSurface> screen(DSurface::Create_Primary());
    if (!screen || screen->Bytes_Per_Pixel() != 2 || DSurface::PrimaryColorMode != COLORMODE_565)
        return 5;
    DSurface image(w, h, true);
    if (!image.Get_DD_Surface() || !draw_card(image)) return 6;
    if (!screen->Blit_From(screen->Get_Rect(), image, image.Get_Rect(), false, false)) return 7;
    Wait_Blit();
    return 0;
}
