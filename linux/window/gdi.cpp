// SPDX-License-Identifier: GPL-3.0-or-later
#include "internal.h"
#include <algorithm>
#include <cstdlib>
#include <utility>

namespace {
struct Object {
    int kind;
    LOGFONTA font{};
    COLORREF color{};
};

struct Context {
    HWND window;
    bool drew = false;
    COLORREF text = RGB(0,0,0), background = RGB(255,255,255);
    int mode = OPAQUE, graphics = GM_COMPATIBLE;
    POINT viewport{}, origin{};
    std::vector<Context> saved;
    HGDIOBJ font = GetStockObject(SYSTEM_FONT);
    HGDIOBJ brush = GetStockObject(WHITE_BRUSH);
    explicit Context(HWND h) : window(h) {}
};
std::map<HGDIOBJ, Object>& objects()
{
    static std::map<HGDIOBJ, Object> table;
    return table;
}
std::map<HDC, Context>& contexts()
{
    static std::map<HDC, Context> table;
    return table;
}

template <typename Handle>
Handle next_handle()
{
    return reinterpret_cast<Handle>((++ra2::window::desktop().serial * 4) + 2);
}

Context* get(HDC dc)
{
    auto it = contexts().find(dc);
    return it == contexts().end() ? nullptr : &it->second;
}
} // namespace

void ra2::window::clear_gdi()
{
    contexts().clear();
    objects().clear();
}

HDC WINAPI GetDC(HWND h)
{
    if (h && !ra2::window::find(h)) return nullptr;
    auto dc = next_handle<HDC>();
    contexts().try_emplace(dc, h);
    return dc;
}

int WINAPI ReleaseDC(HWND h, HDC dc)
{
    auto ctx = get(dc);
    if (!ctx || ctx->window != h) return 0;
    const bool draw = ctx->drew;
    contexts().erase(dc);
    if (draw) ra2::window::refresh_controls();
    return 1;
}
HDC WINAPI BeginPaint(HWND h, PAINTSTRUCT* ps)
{
    auto w = ra2::window::find(h);
    if (!ps || !w) return nullptr;
    *ps = {};
    if (!GetUpdateRect(h, &ps->rcPaint, FALSE)) GetClientRect(h, &ps->rcPaint);
    ps->fErase = w->erase;
    if (w->erase) {
        auto& area = ps->rcPaint;
        for (auto it = w->text_runs.begin(); it != w->text_runs.end();) {
            auto [x, y] = it->first;
            if (x >= area.left && x < area.right && y >= area.top && y < area.bottom)
                it = w->text_runs.erase(it);
            else ++it;
        }
    }
    ValidateRect(h, nullptr);
    return ps->hdc = GetDC(h);
}

BOOL WINAPI EndPaint(HWND h, const PAINTSTRUCT* ps) { return ps && ReleaseDC(h, ps->hdc); }

int WINAPI GetDeviceCaps(HDC, int index)
{
    switch (index) {
    case BITSPIXEL: return 16;
    case PLANES: return 1;
    case HORZRES: return GetSystemMetrics(SM_CXSCREEN);
    case VERTRES: return GetSystemMetrics(SM_CYSCREEN);
    case LOGPIXELSX: case LOGPIXELSY: return 96;
    case NUMCOLORS: return -1;
    case TECHNOLOGY: return DT_RASDISPLAY;
    default: return 0;
    }
}

HGDIOBJ WINAPI GetStockObject(int id)
{
    HGDIOBJ handle = reinterpret_cast<HGDIOBJ>(uintptr_t(id + 1) * 4 + 3);
    auto& obj = objects()[handle];
    obj.kind = id >= OEM_FIXED_FONT ? OBJ_FONT : OBJ_BRUSH;
    if (id == WHITE_BRUSH) obj.color = RGB(255,255,255);
    return handle;
}

HBRUSH WINAPI CreateSolidBrush(COLORREF color)
{
    auto brush = next_handle<HBRUSH>();
    objects()[brush] = {OBJ_BRUSH, {}, color};
    return brush;
}

HFONT WINAPI CreateFontIndirectA(const LOGFONTA* font)
{
    if (!font) return nullptr;
    auto handle = next_handle<HFONT>();
    objects()[handle] = {OBJ_FONT, *font};
    return handle;
}

BOOL WINAPI DeleteObject(HGDIOBJ obj)
{
    if ((uintptr_t(obj) & 3) == 3) return FALSE;
    return objects().erase(obj);
}

HGDIOBJ WINAPI SelectObject(HDC dc, HGDIOBJ obj)
{
    auto c = get(dc);
    auto it = objects().find(obj);
    if (!c || it == objects().end()) return nullptr;
    return std::exchange(it->second.kind == OBJ_FONT ? c->font : c->brush, obj);
}

COLORREF WINAPI GetBkColor(HDC dc) { auto c = get(dc); return c ? c->background : CLR_INVALID; }
int WINAPI GetBkMode(HDC dc) { auto c = get(dc); return c ? c->mode : 0; }
COLORREF WINAPI GetTextColor(HDC dc) { auto c = get(dc); return c ? c->text : CLR_INVALID; }
COLORREF WINAPI SetBkColor(HDC dc, COLORREF color)
{
    auto c = get(dc);
    return c ? std::exchange(c->background, color) : CLR_INVALID;
}

int WINAPI SetBkMode(HDC dc, int mode)
{
    auto c = get(dc);
    return c ? std::exchange(c->mode, mode) : 0;
}

COLORREF WINAPI SetTextColor(HDC dc, COLORREF color)
{
    auto c = get(dc);
    return c ? std::exchange(c->text, color) : CLR_INVALID;
}

DWORD WINAPI GetSysColor(int index)
{
    switch (index) {
    case COLOR_WINDOW: case COLOR_HIGHLIGHTTEXT: case COLOR_BTNHIGHLIGHT: return RGB(255,255,255);
    case COLOR_BTNFACE: return RGB(192,192,192);
    case COLOR_BTNSHADOW: case COLOR_GRAYTEXT: return RGB(128,128,128);
    case COLOR_HIGHLIGHT: return RGB(0,0,128);
    default: return RGB(0,0,0);
    }
}

BOOL WINAPI GetTextMetricsA(HDC dc, TEXTMETRICA* tm)
{
    auto c = get(dc);
    if (!c || !tm) return FALSE;
    const auto& font = objects()[c->font].font;
    *tm = {};
    tm->tmHeight = font.lfHeight ? std::abs(font.lfHeight) : 8;
    tm->tmAscent = tm->tmHeight * 3 / 4;
    tm->tmDescent = tm->tmHeight - tm->tmAscent;
    tm->tmAveCharWidth = tm->tmMaxCharWidth = font.lfWidth ? std::abs(font.lfWidth) : 8;
    tm->tmWeight = font.lfWeight;
    tm->tmFirstChar = 32;
    tm->tmLastChar = 126;
    return TRUE;
}

BOOL WINAPI TextOutA(HDC dc, int x, int y, LPCSTR text, int n)
{
    auto c = get(dc);
    if (!c || !text || n < 0 || !SDL_IsMainThread()) return FALSE;
    auto& d = ra2::window::desktop();
    auto w = ra2::window::find(c->window ? c->window : d.top.load());
    if (!w || !d.renderer) return FALSE;
    x += c->viewport.x - c->origin.x;
    y += c->viewport.y - c->origin.y;
    TEXTMETRICA tm{};
    if (!GetTextMetricsA(dc, &tm)) return FALSE;
    // DebugPage updates individual cells. Retain each cell across
    // DirectDraw presents, and flush the whole batch once on ReleaseDC.
    w->text_runs[{x, y}] = {std::string(text, n), c->text, c->background, c->mode == OPAQUE, tm.tmHeight};
    c->drew = true;
    d.refresh = true;
    return TRUE;
}

int WINAPI SaveDC(HDC dc)
{
    auto c = get(dc);
    if (!c) return 0;
    auto saved = std::move(c->saved);
    c->saved.clear();
    saved.emplace_back(*c);
    c->saved = std::move(saved);
    return c->saved.size();
}

BOOL WINAPI RestoreDC(HDC dc, int n)
{
    auto c = get(dc);
    if (!c || !n) return FALSE;
    int index = n > 0 ? n - 1 : int(c->saved.size()) + n;
    if (index < 0 || unsigned(index) >= c->saved.size()) return FALSE;
    auto saved = std::move(c->saved);
    const bool drew = c->drew;
    *c = std::move(saved[index]);
    c->drew |= drew;
    saved.erase(saved.begin() + index, saved.end());
    c->saved = std::move(saved);
    return TRUE;
}

int WINAPI SetGraphicsMode(HDC dc, int mode)
{
    auto c = get(dc);
    return c ? std::exchange(c->graphics, mode) : 0;
}

BOOL WINAPI ModifyWorldTransform(HDC dc, const XFORM*, DWORD operation)
{
    if (operation != MWT_IDENTITY) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    return get(dc) != nullptr;
}

BOOL WINAPI SetViewportOrgEx(HDC dc, int x, int y, POINT* previous)
{
    auto c = get(dc);
    if (!c) return FALSE;
    if (previous) *previous = c->viewport;
    c->viewport = {x, y};
    return TRUE;
}

BOOL WINAPI SetWindowOrgEx(HDC dc, int x, int y, POINT* previous)
{
    auto c = get(dc);
    if (!c) return FALSE;
    if (previous) *previous = c->origin;
    c->origin = {x, y};
    return TRUE;
}

BOOL WINAPI DPtoLP(HDC dc, POINT* points, int n)
{
    auto c = get(dc);
    if (!c || !points || n < 0) return FALSE;
    for (int i = 0; i < n; ++i) {
        points[i].x += c->origin.x - c->viewport.x;
        points[i].y += c->origin.y - c->viewport.y;
    }
    return TRUE;
}
