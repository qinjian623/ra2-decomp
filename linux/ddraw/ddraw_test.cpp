// SPDX-License-Identifier: GPL-3.0-or-later
#include "ra2_ddraw.h"
#include <SDL3/SDL.h>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <limits>
#include <windows.h>
#include <ddraw.h>

#define CHECK(expr)                                                                                      \
    do {                                                                                                 \
        if (!(expr)) {                                                                                   \
            std::fprintf(stderr, "%s:%d: %s (SDL: %s)\n", __FILE__, __LINE__, #expr, SDL_GetError());    \
            std::abort();                                                                                \
        }                                                                                                \
    } while (false)

namespace
{
using Pixel = std::uint16_t;
constexpr int width = 5, height = 4;
constexpr Pixel red = 0xf800, green = 0x07e0, blue = 0x001f;
struct Screen {
    SDL_Renderer* renderer;
    SDL_Texture* texture;
    int frames = 0;
    SDL_Color first{};
    int updates = -1;
    Ra2Region updated{};
};

// Exercise the same window/renderer lifetime as the Linux main window.
// Read the rendered color back, so a BGR/RGB or stride mismatch is visible.
int present(void* user, const void* pixels, int w, int h, int pitch, const Ra2Region* regions, int count)
{
    auto& screen = *static_cast<Screen*>(user);
    CHECK(w == width && h == height && pitch == 12);
    screen.updates = regions ? count : -1;
    screen.updated = regions && count ? *regions : Ra2Region{};
    if (!regions) CHECK(SDL_UpdateTexture(screen.texture, nullptr, pixels, pitch));
    for (int i = 0; i < count; ++i) {
        const auto& r = regions[i];
        CHECK(r.x >= 0 && r.y >= 0 && r.w > 0 && r.h > 0 && r.x + r.w <= w && r.y + r.h <= h);
        SDL_Rect rect{r.x, r.y, r.w, r.h};
        auto first = static_cast<const Uint8*>(pixels) + r.y * pitch + r.x * sizeof(Pixel);
        CHECK(SDL_UpdateTexture(screen.texture, &rect, first, pitch));
    }
    CHECK(SDL_RenderClear(screen.renderer));
    CHECK(SDL_RenderTexture(screen.renderer, screen.texture, nullptr, nullptr));
    SDL_Surface* frame = SDL_RenderReadPixels(screen.renderer, nullptr);
    CHECK(frame);
    auto& c = screen.first;
    CHECK(SDL_ReadSurfacePixel(frame, 0, 0, &c.r, &c.g, &c.b, &c.a));
    SDL_DestroySurface(frame);
    CHECK(SDL_RenderPresent(screen.renderer));
    ++screen.frames;
    return 1;
}

HRESULT CALLBACK count_modes(DDSURFACEDESC* d, void* user)
{
    CHECK(d->dwSize == sizeof(*d));
    CHECK(d->ddpfPixelFormat.dwRGBBitCount == 16);
    CHECK(d->ddpfPixelFormat.dwGBitMask == green);
    if (d->dwFlags & DDSD_REFRESHRATE) CHECK(d->dwRefreshRate == 75);
    ++*static_cast<int*>(user);
    return DDENUMRET_OK;
}

void device_test(IDirectDraw* dd, HWND hwnd)
{
    CHECK(dd->SetCooperativeLevel(hwnd, DDSCL_FULLSCREEN | DDSCL_EXCLUSIVE) == DD_OK);
    CHECK(dd->SetDisplayMode(640, 480, 8) == DDERR_INVALIDMODE);
    CHECK(dd->SetDisplayMode(0, 480, 16) == DDERR_INVALIDMODE);
    CHECK(dd->SetDisplayMode(640, 480, 16) == DD_OK);
    CHECK(dd->GetMonitorFrequency(nullptr) == DDERR_INVALIDPARAMS);
    CHECK(dd->GetScanLine(nullptr) == DDERR_INVALIDPARAMS);
    CHECK(dd->GetVerticalBlankStatus(nullptr) == DDERR_INVALIDPARAMS);
    CHECK(dd->WaitForVerticalBlank(0, nullptr) == DDERR_INVALIDPARAMS);
    CHECK(dd->WaitForVerticalBlank(DDWAITVB_BLOCKBEGINEVENT, nullptr) == DDERR_UNSUPPORTED);
    DWORD rate;
    CHECK(dd->GetMonitorFrequency(&rate) == DD_OK && rate == 60);
    const auto before = SDL_GetTicksNS();
    for (int i = 0; i < 3; ++i) {
        CHECK(dd->WaitForVerticalBlank(DDWAITVB_BLOCKBEGIN, nullptr) == DD_OK);
        BOOL blank = -1;
        CHECK(dd->GetVerticalBlankStatus(&blank) == DD_OK && (blank == FALSE || blank == TRUE));
        CHECK(dd->WaitForVerticalBlank(DDWAITVB_BLOCKEND, nullptr) == DD_OK);
        DWORD line = ~0u;
        const auto result = dd->GetScanLine(&line);
        CHECK((result == DD_OK && line < 480) || result == DDERR_VERTICALBLANKINPROGRESS);
    }
    // Three complete pairs span at least two periods, irrespective of the
    // starting phase. A slow machine can oversleep any individual wait.
    CHECK(SDL_GetTicksNS() - before >= 30000000);
    ra2_ddraw_set_refresh(74.97f);
    CHECK(dd->GetMonitorFrequency(&rate) == DD_OK && rate == 75);
    DDSURFACEDESC desc{};
    desc.dwSize = sizeof(desc);
    CHECK(dd->GetDisplayMode(&desc) == DD_OK);
    CHECK(desc.dwWidth == 640 && desc.dwHeight == 480 && desc.lPitch == 1280);
    CHECK((desc.dwFlags & DDSD_REFRESHRATE) && desc.dwRefreshRate == 75);
    int count = 0;
    CHECK(dd->EnumDisplayModes(0, nullptr, &count, count_modes) == DD_OK);
    CHECK(count > 3);
    count = 0;
    desc.dwFlags = DDSD_WIDTH | DDSD_HEIGHT;
    CHECK(dd->EnumDisplayModes(0, &desc, &count, count_modes) == DD_OK && count == 1);
    desc.dwFlags |= DDSD_REFRESHRATE;
    count = 0;
    CHECK(dd->EnumDisplayModes(DDEDM_REFRESHRATES, &desc, &count, count_modes) == DD_OK && count == 1);
    desc.dwRefreshRate = 50;
    count = 0;
    CHECK(dd->EnumDisplayModes(DDEDM_REFRESHRATES, &desc, &count, count_modes) == DD_OK && count == 0);
    void* result = nullptr;
    CHECK(dd->QueryInterface(IID_IDirectDraw7, &result) == E_NOINTERFACE && !result);
    CHECK(dd->QueryInterface(IID_IDirectDraw2, &result) == DD_OK && result);
    auto* dd2 = static_cast<IDirectDraw2*>(result);
    CHECK(dd2->QueryInterface(__uuidof(IUnknown), &result) == DD_OK && result == dd);
    CHECK(dd->Release() == 2);
    CHECK(dd2->SetDisplayMode(800, 600, 16, 0, 0) == DD_OK);
    CHECK(dd2->SetDisplayMode(800, 600, 16, 75, 0) == DD_OK);
    CHECK(dd2->SetDisplayMode(800, 600, 16, 60, 0) == DDERR_UNSUPPORTED);
    ra2_ddraw_set_refresh(0);
    CHECK(dd2->SetDisplayMode(800, 600, 16, 60, 0) == DD_OK);
    DWORD total = 0, free = 0;
    CHECK(dd2->GetAvailableVidMem(nullptr, &total, &free) == DD_OK);
    CHECK(total && total == free);
    CHECK(dd2->Release() == 1);

    struct {
        DDCAPS caps{};
        DWORD sentinel = 0xdeadbeef;
    } data;
    CHECK(dd->GetCaps(&data.caps, nullptr) == DDERR_INVALIDPARAMS);
    data.caps.dwSize = sizeof(data.caps);
    CHECK(dd->GetCaps(&data.caps, nullptr) == DD_OK);
    CHECK(data.caps.dwVidMemTotal == total && data.sentinel == 0xdeadbeef);
    CHECK((data.caps.dwCaps & DDCAPS_NOHARDWARE) && !(data.caps.dwCaps & DDCAPS_3D));
    CHECK(dd->RestoreDisplayMode() == DD_OK);
    CHECK(dd->SetCooperativeLevel(hwnd, DDSCL_NORMAL) == DD_OK);
}

IDirectDrawSurface* offscreen(IDirectDraw* dd, DWORD w, DWORD h)
{
    DDSURFACEDESC d{};
    d.dwSize = sizeof(d);
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT;
    d.dwWidth = w;
    d.dwHeight = h;
    IDirectDrawSurface* surface = nullptr;
    d.ddsCaps.dwCaps = DDSCAPS_3DDEVICE | DDSCAPS_OFFSCREENPLAIN;
    CHECK(dd->CreateSurface(&d, &surface, nullptr) == DDERR_NO3D && !surface);
    d.ddsCaps.dwCaps = DDSCAPS_SYSTEMMEMORY;
    CHECK(dd->CreateSurface(&d, &surface, nullptr) == DD_OK && surface);
    return surface;
}

IDirectDrawSurface* primary(IDirectDraw* dd, bool flip)
{
    DDSURFACEDESC d{};
    d.dwSize = sizeof(d);
    d.dwFlags = DDSD_CAPS;
    d.ddsCaps.dwCaps = DDSCAPS_PRIMARYSURFACE;
    if (flip) {
        d.dwFlags |= DDSD_BACKBUFFERCOUNT;
        d.dwBackBufferCount = 1;
        d.ddsCaps.dwCaps |= DDSCAPS_FLIP | DDSCAPS_COMPLEX;
    }
    IDirectDrawSurface *surface = nullptr, *second = nullptr;
    CHECK(dd->CreateSurface(&d, &surface, nullptr) == DD_OK && surface);
    CHECK(dd->CreateSurface(&d, &second, nullptr) == DDERR_PRIMARYSURFACEALREADYEXISTS && !second);
    CHECK(surface->GetSurfaceDesc(&d) == DD_OK);
    CHECK(d.dwWidth == width && d.dwHeight == height && d.lPitch == 12);
    CHECK(d.ddpfPixelFormat.dwRBitMask == red && d.ddpfPixelFormat.dwBBitMask == blue);
    CHECK(dd->SetDisplayMode(800, 600, 16) == DDERR_SURFACEBUSY);
    return surface;
}

HRESULT fill(IDirectDrawSurface* surface, Pixel color, RECT* rect = nullptr)
{
    DDBLTFX fx{};
    fx.dwSize = sizeof(fx);
    fx.dwFillColor = color;
    return surface->Blt(rect, nullptr, nullptr, DDBLT_WAIT | DDBLT_COLORFILL, &fx);
}

Pixel at(IDirectDrawSurface* surface, int x, int y)
{
    RECT rect = {x, y, x + 1, y + 1};
    DDSURFACEDESC d{};
    d.dwSize = sizeof(d);
    CHECK(surface->Lock(&rect, &d, DDLOCK_READONLY, nullptr) == DD_OK);
    Pixel value = *static_cast<Pixel*>(d.lpSurface);
    CHECK(surface->Unlock(d.lpSurface) == DD_OK);
    return value;
}

void blit_test(IDirectDraw* dd)
{
    auto* s = offscreen(dd, width, height);
    DDSURFACEDESC d{};
    d.dwSize = sizeof(d);
    RECT bad = {0, 0, width + 1, height};
    CHECK(s->Lock(&bad, &d, 0, nullptr) == DDERR_INVALIDRECT);
    CHECK(s->Lock(nullptr, &d, DDLOCK_SURFACEMEMORYPTR | DDLOCK_WAIT, nullptr) == DD_OK);
    CHECK(d.lPitch == 12 && d.lpSurface);
    CHECK(s->Lock(nullptr, &d, DDLOCK_WAIT, nullptr) == DDERR_SURFACEBUSY);
    CHECK(s->GetBltStatus(DDGBS_CANBLT) == DDERR_WASSTILLDRAWING);
    CHECK(fill(s, 0) == DDERR_SURFACEBUSY);
    CHECK(s->Unlock(&d) == DDERR_INVALIDPARAMS);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            static_cast<Pixel*>(d.lpSurface)[y * d.lPitch / 2 + x] = y * 10 + x;
    CHECK(s->Unlock(d.lpSurface) == DD_OK);
    CHECK(s->Unlock(nullptr) == DDERR_NOTLOCKED);
    CHECK(s->GetBltStatus(DDGBS_ISBLTDONE) == DD_OK);
    RECT src = {0, 0, 4, 3}, dst = {1, 1, 5, 4};
    CHECK(s->Blt(&dst, s, &src, DDBLT_WAIT, nullptr) == DD_OK);
    CHECK(at(s, 2, 2) == 11 && at(s, 4, 3) == 23 && at(s, 0, 2) == 20);
    CHECK(s->Blt(&src, s, &dst, DDBLT_WAIT, nullptr) == DD_OK);
    CHECK(at(s, 3, 2) == 23 && at(s, 0, 0) == 0);
    RECT subset = {0, 0, 2, 2};
    CHECK(s->Blt(nullptr, s, &subset, 0, nullptr) == DD_OK);
    CHECK(at(s, 2, 1) == 0 && at(s, 3, 1) == 1 && at(s, 4, 3) == 11);

    auto* t = offscreen(dd, width, height);
    CHECK(fill(t, red) == DD_OK);
    DDCOLORKEY key = {0, 1};
    CHECK(t->Blt(nullptr, s, nullptr, DDBLT_KEYSRC, nullptr) == DDERR_NOCOLORKEY);
    CHECK(s->SetColorKey(DDCKEY_SRCBLT | DDCKEY_COLORSPACE, &key) == DD_OK);
    CHECK(t->BltFast(0, 0, s, nullptr, DDBLTFAST_SRCCOLORKEY) == DD_OK);
    CHECK(at(t, 4, 1) == red && at(t, 0, 2) == 10);
    key = {red, red};
    CHECK(t->SetColorKey(DDCKEY_DESTBLT, &key) == DD_OK);
    CHECK(fill(s, blue) == DD_OK);
    CHECK(t->Blt(nullptr, s, nullptr, DDBLT_KEYDEST, nullptr) == DD_OK);
    CHECK(at(t, 4, 1) == blue && at(t, 0, 2) == 10);
    DDBLTFX fx{};
    fx.dwSize = sizeof(fx);
    fx.ddckSrcColorkey = {blue, blue};
    CHECK(t->Blt(nullptr, s, nullptr, DDBLT_KEYSRCOVERRIDE, &fx) == DD_OK);
    CHECK(at(t, 0, 2) == 10);
    CHECK(s->SetColorKey(DDCKEY_SRCBLT, nullptr) == DD_OK);
    CHECK(s->GetColorKey(DDCKEY_SRCBLT, &key) == DDERR_NOCOLORKEY);
    CHECK(t->Blt(&bad, s, nullptr, 0, nullptr) == DDERR_INVALIDRECT);
    CHECK(t->Blt(nullptr, s, &bad, 0, nullptr) == DDERR_INVALIDRECT);
    CHECK(t->Blt(nullptr, s, nullptr, DDBLT_ROP, &fx) == DDERR_UNSUPPORTED);
    CHECK(t->Release() == 0 && s->Release() == 0);
}

void color_key_test(IDirectDraw* dd)
{
    DDSURFACEDESC d{};
    d.dwSize = sizeof(d);
    d.dwFlags = DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_CKSRCBLT | DDSD_CKDESTBLT;
    d.ddsCaps.dwCaps = DDSCAPS_SYSTEMMEMORY;
    d.dwWidth = 4;
    d.dwHeight = 1;
    d.ddckCKSrcBlt = {blue + 1, blue};
    d.ddckCKDestBlt = {green, green};
    IDirectDrawSurface *src = nullptr, *dst = nullptr;
    CHECK(dd->CreateSurface(&d, &src, nullptr) == DDERR_INVALIDPARAMS && !src);
    d.ddckCKSrcBlt = {blue, blue + 1};
    d.ddckCKDestBlt.dwColorSpaceHighValue = 0x10000;
    CHECK(dd->CreateSurface(&d, &dst, nullptr) == DDERR_INVALIDPARAMS && !dst);
    d.ddckCKDestBlt.dwColorSpaceHighValue = green;
    CHECK(dd->CreateSurface(&d, &src, nullptr) == DD_OK && src);
    CHECK(dd->CreateSurface(&d, &dst, nullptr) == DD_OK && dst);

    // Both endpoints of the blue range are transparent. Only the third
    // pixel has both an opaque source and a matching green destination.
    RECT first{0, 0, 1, 1}, second{1, 0, 2, 1}, last{3, 0, 4, 1};
    CHECK(fill(src, red) == DD_OK && fill(dst, green) == DD_OK);
    CHECK(fill(src, blue, &first) == DD_OK && fill(src, blue + 1, &second) == DD_OK);
    CHECK(fill(dst, blue, &last) == DD_OK);
    CHECK(dst->Blt(nullptr, src, nullptr, DDBLT_KEYSRC | DDBLT_KEYDEST, nullptr) == DD_OK);
    CHECK(at(dst, 0, 0) == green && at(dst, 1, 0) == green);
    CHECK(at(dst, 2, 0) == red && at(dst, 3, 0) == blue);

    DDCOLORKEY key{};
    CHECK(src->GetColorKey(DDCKEY_SRCBLT, &key) == DD_OK);
    CHECK(key.dwColorSpaceLowValue == blue && key.dwColorSpaceHighValue == blue + 1);
    key = {red, 0}; // Without DDCKEY_COLORSPACE the low endpoint alone is used.
    CHECK(src->SetColorKey(DDCKEY_SRCBLT, &key) == DD_OK);
    CHECK(src->Lock(nullptr, &d, DDLOCK_READONLY, nullptr) == DD_OK);
    CHECK((d.dwFlags & DDSD_CKSRCBLT) && d.ddckCKSrcBlt.dwColorSpaceLowValue == red &&
          d.ddckCKSrcBlt.dwColorSpaceHighValue == red);
    CHECK(src->Unlock(d.lpSurface) == DD_OK);
    CHECK(src->SetColorKey(DDCKEY_SRCBLT, nullptr) == DD_OK);
    CHECK(src->GetSurfaceDesc(&d) == DD_OK && !(d.dwFlags & DDSD_CKSRCBLT));
    CHECK((d.dwFlags & DDSD_CKDESTBLT) && d.ddckCKDestBlt.dwColorSpaceLowValue == green);
    CHECK(dst->Blt(nullptr, src, nullptr, DDBLT_KEYSRC, nullptr) == DDERR_NOCOLORKEY);
    CHECK(src->Release() == 0 && dst->Release() == 0);
}

void screen_test(IDirectDraw* dd, HWND hwnd, Screen& screen)
{
    auto* p = primary(dd, false);
    auto* source = offscreen(dd, 2, 2);
    CHECK(fill(source, green) == DD_OK && !screen.frames);
    CHECK(fill(p, red) == DD_OK && screen.frames == 1 && screen.first.r == 255);
    IDirectDrawClipper* clipper = nullptr;
    CHECK(dd->CreateClipper(0, &clipper, nullptr) == DD_OK);
    CHECK(clipper->SetHWnd(0, hwnd) == DD_OK);
    CHECK(p->SetClipper(clipper) == DD_OK && clipper->Release() == 1);
    RECT visible = {-1, -1, 1, 1};
    CHECK(p->Blt(&visible, source, nullptr, 0, nullptr) == DD_OK);
    CHECK(screen.frames == 2 && screen.first.r == 0 && screen.first.g == 255);
    CHECK(at(p, 1, 0) == red && screen.frames == 2);
    CHECK(p->BltFast(0, 0, source, nullptr, 0) == DDERR_BLTFASTCANTCLIP);
    RECT huge = {std::numeric_limits<LONG>::min(), 0, std::numeric_limits<LONG>::max(), 1};
    CHECK(p->Blt(&huge, source, nullptr, 0, nullptr) == DD_OK);
    CHECK(at(p, 4, 0) == green && at(p, 1, 1) == red);
    CHECK(p->SetClipper(nullptr) == DD_OK);
    DDSURFACEDESC d{};
    d.dwSize = sizeof(d);
    CHECK(p->Lock(nullptr, &d, DDLOCK_WRITEONLY, nullptr) == DD_OK);
    *static_cast<Pixel*>(d.lpSurface) = blue;
    CHECK(p->Unlock(d.lpSurface) == DD_OK && screen.frames == 4 && screen.first.b == 255);
    CHECK(p->Flip(nullptr, 0) == DDERR_NOTFLIPPABLE);
    CHECK(p->Release() == 0 && source->Release() == 0);
    p = primary(dd, true);
    IDirectDrawSurface* back = nullptr;
    DDSCAPS caps{DDSCAPS_BACKBUFFER};
    CHECK(p->GetAttachedSurface(&caps, &back) == DD_OK && back);
    CHECK(fill(back, red) == DD_OK && screen.frames == 4);
    CHECK(p->Flip(nullptr, DDFLIP_WAIT) == DD_OK && screen.frames == 5 && screen.first.r == 255);
    CHECK(at(back, 0, 0) == 0);
    CHECK(back->Release() == 1 && p->Release() == 0);

    // Sidebar, credit strip, then map. Reading the primary sees the updates
    // immediately, but the user sees only the complete frame.
    p = primary(dd, false);
    ra2_ddraw_begin_frame();
    CHECK(fill(p, red) == DD_OK && screen.frames == 5);
    ra2_ddraw_begin_frame();
    CHECK(fill(p, blue) == DD_OK && at(p, 0, 0) == blue);
    CHECK(ra2_ddraw_end_frame() && screen.frames == 5);
    CHECK(fill(p, green) == DD_OK && screen.frames == 5);
    CHECK(ra2_ddraw_end_frame() && screen.frames == 6 && screen.first.g == 255);
    ra2_ddraw_begin_frame();
    CHECK(ra2_ddraw_end_frame() && screen.frames == 6);
    ra2_ddraw_begin_frame();
    CHECK(fill(p, red) == DD_OK && p->Release() == 0);
    CHECK(ra2_ddraw_end_frame() && screen.frames == 6);
    CHECK(!ra2_ddraw_end_frame());

    p = primary(dd, false);
    source = offscreen(dd, width, height);
    CHECK(fill(source, green) == DD_OK);
    auto frame = [&] {
        ra2_ddraw_begin_frame();
        CHECK(p->Blt(nullptr, source, nullptr, 0, nullptr) == DD_OK);
        CHECK(ra2_ddraw_end_frame());
    };
    frame();
    CHECK(screen.updates == -1 && screen.first.g == 255);
    frame();
    CHECK(!screen.updates);
    RECT pixel = {0, 0, 1, 1};
    CHECK(fill(source, blue, &pixel) == DD_OK);
    frame();
    CHECK(screen.updates == 1 && screen.first.b == 255 && at(p, 1, 0) == green);
    // Legacy mouse blits lock the whole primary, even to read the background.
    // Only the final cursor should appear. Clip negative coordinates, restore
    // the read state on return and join the nested map update.
    const int start = screen.frames;
    {
        ra2::ddraw::CursorPixels save;
        CHECK(p->Lock(nullptr, &d, DDLOCK_WAIT, nullptr) == DD_OK);
        CHECK(*static_cast<Pixel*>(d.lpSurface) == blue);
        CHECK(p->Unlock(d.lpSurface) == DD_OK);
    }
    CHECK(screen.frames == start);
    {
        ra2::ddraw::DisplayFrame input;
        {
            ra2::ddraw::DisplayFrame mouse;
            ra2::ddraw::CursorPixels erase({-2, -1, 3, 2});
            CHECK(p->Lock(nullptr, &d, DDLOCK_WAIT, nullptr) == DD_OK);
            *static_cast<Pixel*>(d.lpSurface) = green;
            CHECK(p->Unlock(nullptr) == DD_OK);
            {
                ra2::ddraw::CursorPixels read;
                CHECK(p->Lock(nullptr, &d, DDLOCK_WAIT, nullptr) == DD_OK);
                CHECK(p->Unlock(nullptr) == DD_OK);
            }
            CHECK(p->Lock(nullptr, &d, DDLOCK_WAIT, nullptr) == DD_OK);
            *static_cast<Pixel*>(d.lpSurface) = red;
            CHECK(p->Unlock(nullptr) == DD_OK);
        }
        CHECK(screen.frames == start && screen.first.b == 255);
    }
    CHECK(screen.frames == start + 1 && screen.updates == 1 && screen.first.r == 255);
    CHECK(!screen.updated.x && !screen.updated.y && screen.updated.w == 1 && screen.updated.h == 1);
    {
        ra2::ddraw::DisplayFrame input;
        {
            ra2::ddraw::CursorPixels move({width-1, height-1, 48, 48});
            CHECK(p->Lock(nullptr, &d, DDLOCK_WAIT, nullptr) == DD_OK);
            CHECK(p->Unlock(nullptr) == DD_OK);
        }
        frame();
        CHECK(screen.frames == start + 1);
    }
    CHECK(screen.frames == start + 2 && screen.first.b == 255);
    CHECK(screen.updates == 1 && screen.updated.w == width && screen.updated.h == height);
    // A queued, full-screen movie can start from the radar's Draw_It.
    ra2_ddraw_begin_frame();
    {
        const int before = screen.frames;
        ra2::ddraw::ImmediateFrames movie;
        CHECK(fill(p, red) == DD_OK && screen.frames == before + 1 && screen.first.r == 255);
        CHECK(fill(p, green) == DD_OK && screen.frames == before + 2 && screen.first.g == 255);
    }
    CHECK(p->Blt(nullptr, source, nullptr, 0, nullptr) == DD_OK && screen.first.g == 255);
    CHECK(ra2_ddraw_end_frame() && screen.first.b == 255);
    CHECK(p->Release() == 0 && source->Release() == 0);
}
} // namespace

int main()
{
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    SDL_Window* window = SDL_CreateWindow("DirectDraw test", width, height, SDL_WINDOW_HIDDEN);
    CHECK(window);
    auto* renderer = SDL_CreateRenderer(window, "software");
    CHECK(renderer);
    auto* texture =
        SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, width, height);
    CHECK(texture);
    Screen screen{renderer, texture};
    CHECK(!ra2_ddraw_set_output(-1, height, present, nullptr, &screen));
    CHECK(ra2_ddraw_set_output(width, height, present, nullptr, &screen));
    IDirectDraw* dd = nullptr;
    GUID bad{};
    CHECK(DirectDrawCreate(&bad, &dd, nullptr) == DDERR_INVALIDDIRECTDRAWGUID && !dd);
    CHECK(DirectDrawCreate(nullptr, &dd, nullptr) == DD_OK && dd);
    device_test(dd, reinterpret_cast<HWND>(window));
    blit_test(dd);
    color_key_test(dd);
    screen_test(dd, reinterpret_cast<HWND>(window), screen);
    DDCAPS caps{};
    caps.dwSize = sizeof(caps);
    CHECK(dd->GetCaps(&caps, nullptr) == DD_OK && caps.dwVidMemFree == caps.dwVidMemTotal);
    CHECK(dd->Release() == 0);
    CHECK(ra2_ddraw_set_output(0, 0, nullptr, nullptr, nullptr));
    SDL_DestroyTexture(texture);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
