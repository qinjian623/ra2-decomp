// SPDX-License-Identifier: GPL-3.0-or-later
#include "ra2_ddraw.h"
#include "display_modes.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <vector>

#ifdef __APPLE__
#include "metal_pixels.h"
#include "surface_ops.h"
#endif
#include <windows.h>
#include <objbase.h>
#include <initguid.h>
#include <ddraw.h>

namespace
{
using Pixel = std::uint16_t;
using Guard = std::lock_guard<std::recursive_mutex>;

// The engine and its mouse handler can access the same surface. Calls are
// synchronous. A successful Lock owns the pixels until Unlock, even between
// calls. Keep registration and presentation serialized with those operations.
std::recursive_mutex raster;
struct Output {
    DWORD width = 800, height = 600;
    Ra2Present present = nullptr;
    Ra2Fullscreen fullscreen = nullptr;
    void* userdata = nullptr;
    float hz = 60;
    DWORD frequency() const { return DWORD(hz + 0.5f); }
} output;

// The SDL renderer presents an RGB565 image to a compositor. There is no
// hardware scan-line access. Give all legacy queries a common, monotonic
// software raster at the window's display rate, without polling or changing
// the desktop mode. Reserve the final 5% of each period for vertical blank.
struct Refresh {
    using Clock = std::chrono::steady_clock;
    using Duration = std::chrono::nanoseconds;
    Duration period;
    Duration active;

    explicit Refresh(float hz)
        : period(std::int64_t(1000000000.0 / hz + 0.5)), active(period - period / 20) {}

    Duration phase() const
    {
        return std::chrono::duration_cast<Duration>(Clock::now().time_since_epoch()) % period;
    }
    void wait(bool begin) const
    {
        const auto now = phase();
        auto delay = (begin ? active : period) - now;
        if (delay.count() <= 0) delay += period;
        std::this_thread::sleep_for(delay);
    }
};

constexpr bool valid_size(DWORD width, DWORD height)
{
    return width && height && width <= 8192 && height <= 8192;
}
constexpr DWORD stride(DWORD width) { return (width + 1) & ~1U; }

DDPIXELFORMAT rgb565()
{
    DDPIXELFORMAT format{};
    format.dwSize = sizeof(format);
    format.dwFlags = DDPF_RGB;
    format.dwRGBBitCount = 16;
    format.dwRBitMask = 0xf800;
    format.dwGBitMask = 0x07e0;
    format.dwBBitMask = 0x001f;
    return format;
}

DDSURFACEDESC describe(DWORD width, DWORD height)
{
    DDSURFACEDESC desc{};
    desc.dwSize = sizeof(desc);
    desc.dwFlags = DDSD_WIDTH | DDSD_HEIGHT | DDSD_PITCH | DDSD_PIXELFORMAT;
    desc.dwWidth = width;
    desc.dwHeight = height;
    desc.lPitch = stride(width) * sizeof(Pixel);
    desc.ddpfPixelFormat = rgb565();
    return desc;
}

bool matches(const DDPIXELFORMAT& fmt)
{
    return fmt.dwSize == sizeof(fmt) && fmt.dwFlags == DDPF_RGB && fmt.dwRGBBitCount == 16 &&
           fmt.dwRBitMask == 0xf800 && fmt.dwGBitMask == 0x07e0 && fmt.dwBBitMask == 0x001f;
}

// GetVideoMemory and Get_Free_Video_Memory use the DirectDraw budget to
// size the game's surfaces. Report the actual limit of this software pool.
struct Pool {
    static constexpr DWORD capacity = 128 * 1024 * 1024;
    DWORD used = 0;
    bool primary = false;
    DWORD available() const { return capacity - used; }
};

template <class Impl, class Interface, const GUID& type> struct ComObject : Interface {
    std::atomic<ULONG> refs{1};
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** result) noexcept override
    {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (id != type && id != __uuidof(IUnknown)) return E_NOINTERFACE;
        *result = static_cast<Interface*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() noexcept override
    {
        ULONG n = --refs;
        if (!n) delete static_cast<Impl*>(this);
        return n;
    }
};

// The SDL client occupies the whole virtual display. An attached window
// clipper clips Blt to the client's rectangle. Arbitrary regions aren't used.
class WindowClipper final : public ComObject<WindowClipper, IDirectDrawClipper, IID_IDirectDrawClipper>
{
    HWND window = nullptr;
    bool changed = false;

  public:
    HRESULT STDMETHODCALLTYPE SetHWnd(DWORD flags, HWND w) noexcept override
    {
        if (flags) return DDERR_INVALIDPARAMS;
        Guard lock(raster);
        changed |= window != w;
        window = w;
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE GetHWnd(HWND* w) noexcept override
    {
        if (!w) return DDERR_INVALIDPARAMS;
        Guard lock(raster);
        *w = window;
        return window ? DD_OK : DDERR_NOHWND;
    }
    HRESULT STDMETHODCALLTYPE IsClipListChanged(BOOL* out) noexcept override
    {
        if (!out) return DDERR_INVALIDPARAMS;
        Guard lock(raster);
        *out = changed;
        changed = false;
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE Initialize(IDirectDraw*, DWORD) noexcept override
    {
        return DDERR_ALREADYINITIALIZED;
    }
    HRESULT STDMETHODCALLTYPE GetClipList(RECT*, RGNDATA*, DWORD*) noexcept override
    {
        return DDERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE SetClipList(RGNDATA*, DWORD) noexcept override { return DDERR_UNSUPPORTED; }
};

bool valid_key(const DDCOLORKEY& k)
{
    return k.dwColorSpaceLowValue <= k.dwColorSpaceHighValue && k.dwColorSpaceHighValue <= 0xffff;
}
bool includes(const DDCOLORKEY& k, Pixel value)
{
    return value >= k.dwColorSpaceLowValue && value <= k.dwColorSpaceHighValue;
}

class SoftSurface;
unsigned frame_depth = 0;
const SoftSurface* pending = nullptr; // Cleared by destruction and output changes.
const SoftSurface* last_frame = nullptr;
unsigned immediate = 0;
thread_local const Ra2Region* cursor_pixels = nullptr;

// Compare with the primary while composing a battle frame. This avoids
// keeping another copy of a 4K screen. A 64-row strip bounds the number
// of texture updates even when many scattered units animate at once.
struct Damage {
    static constexpr int band = 64;
    Ra2Region strips[8192 / band]{};
    bool full = false;

    void include(int x, int y, int width)
    {
        auto& r = strips[y / band];
        if (!r.w) {
            r = {x, y, width, 1};
            return;
        }
        const int right = std::max(x + width, r.x + r.w);
        const int bottom = std::max(y + 1, r.y + r.h);
        r.x = std::min(r.x, x);
        r.y = std::min(r.y, y);
        r.w = right - r.x;
        r.h = bottom - r.y;
    }

    void copy_row(Pixel* dst, const Pixel* src, int x, int y, int w)
    {
        if (!std::memcmp(dst, src, w * sizeof(Pixel))) return;
        // Usually the only change is a cursor, a few units or a tooltip.
        constexpr int chunk = 64;
        int left = 0;
        while (w - left > chunk && !std::memcmp(dst + left, src + left, chunk * sizeof(Pixel)))
            left += chunk;
        while (w - left > chunk && !std::memcmp(dst + w - chunk, src + w - chunk, chunk * sizeof(Pixel)))
            w -= chunk;
        std::memcpy(dst + left, src + left, (w - left) * sizeof(Pixel));
        include(x + left, y, w - left);
    }

    void include_cursor(const Ra2Region& r, int width, int height)
    {
        const int left = std::max(0, r.x);
        const int top = std::max(0, r.y);
        const int right = std::min<std::int64_t>(width, std::int64_t(r.x) + r.w);
        const int bottom = std::min<std::int64_t>(height, std::int64_t(r.y) + r.h);
        if (right > left)
            for (int y = top; y < bottom; ++y) include(left, y, right - left);
    }

    int coalesce()
    {
        int count = 0;
        for (const auto& r : strips) {
            if (!r.w) continue;
            if (count && strips[count - 1].x == r.x && strips[count - 1].w == r.w &&
                strips[count - 1].y + strips[count - 1].h == r.y)
                strips[count - 1].h += r.h;
            else
                strips[count++] = r;
        }
        return count;
    }
} damage;


class SoftSurface final : public ComObject<SoftSurface, IDirectDrawSurface, IID_IDirectDrawSurface>
{
    friend class Device;
    std::shared_ptr<Pool> pool;
    DDSURFACEDESC desc;
#ifdef __APPLE__
    std::vector<Pixel, ra2::gpu::PixelAllocator<Pixel>> pixels;
#else
    std::vector<Pixel> pixels;
#endif
    Pixel* locked = nullptr;
    bool readonly = false;
    WindowClipper* clipper = nullptr;
    SoftSurface* back = nullptr;
    std::optional<DDCOLORKEY> source_key, dest_key;

    RECT bounds() const
    {
        return {0, 0, static_cast<LONG>(desc.dwWidth), static_cast<LONG>(desc.dwHeight)};
    }
    bool primary() const { return desc.ddsCaps.dwCaps & DDSCAPS_PRIMARYSURFACE; }
    bool valid(const RECT& r) const
    {
        return r.left >= 0 && r.top >= 0 && r.right > r.left && r.bottom > r.top &&
               r.right <= bounds().right && r.bottom <= bounds().bottom;
    }
    Pixel* ptr(int x, int y) { return pixels.data() + y * stride(desc.dwWidth) + x; }
    HRESULT present(bool partial = false) const
    {
        if (!primary() || !output.present) return DD_OK;
        if (frame_depth && !immediate) {
            if (!partial || this != last_frame) damage.full = true;
            pending = this;
            return DD_OK;
        }
        const bool incremental = partial && !damage.full && this == last_frame;
        const int count = incremental ? damage.coalesce() : 0;
        const bool ok = output.present(output.userdata, pixels.data(), desc.dwWidth, desc.dwHeight,
                                       desc.lPitch, incremental ? damage.strips : nullptr, count);
        last_frame = ok ? this : nullptr;
        return ok ? DD_OK : DDERR_GENERIC;
    }
    HRESULT copy(const RECT& dest, const RECT& visible, SoftSurface& src, const RECT& from,
                 const DDCOLORKEY* skey, const DDCOLORKEY* dkey);

  public:
    SoftSurface(const std::shared_ptr<Pool>& p, DWORD width, DWORD height, DWORD caps)
        : pool(p), desc(describe(width, height)), pixels(stride(width) * height)
    {
        desc.dwFlags |= DDSD_CAPS;
        desc.ddsCaps.dwCaps = caps | DDSCAPS_SYSTEMMEMORY;
        pool->used += pixels.size() * sizeof(Pixel);
        if (primary()) pool->primary = true;
    }
    static bool finish_frame()
    {
        Guard lock(raster);
        if (!frame_depth) return false;
        if (--frame_depth || !pending) return true;
        auto* surface = pending;
        pending = nullptr;
        return surface->present(true) == DD_OK;
    }

    ~SoftSurface()
    {
        Guard lock(raster);
        if (pending == this) pending = nullptr;
        if (last_frame == this) last_frame = nullptr;
        if (back) back->Release();
        if (clipper) clipper->Release();
        if (primary()) pool->primary = false;
        pool->used -= pixels.size() * sizeof(Pixel);
    }

  private:
    HRESULT describe_surface(DDSURFACEDESC* d) const
    {
        if (!d || d->dwSize != sizeof(*d)) return DDERR_INVALIDPARAMS;
        *d = desc;
        // Lock and GetSurfaceDesc report the current keys, including changes
        // made after creation. The immutable description holds neither key.
        if (source_key) {
            d->dwFlags |= DDSD_CKSRCBLT;
            d->ddckCKSrcBlt = *source_key;
        }
        if (dest_key) {
            d->dwFlags |= DDSD_CKDESTBLT;
            d->ddckCKDestBlt = *dest_key;
        }
        return DD_OK;
    }

  public:
    HRESULT STDMETHODCALLTYPE GetSurfaceDesc(DDSURFACEDESC* d) noexcept override
    {
        Guard lock(raster);
        return describe_surface(d);
    }
    HRESULT STDMETHODCALLTYPE GetPixelFormat(DDPIXELFORMAT* f) noexcept override
    {
        if (!f || f->dwSize != sizeof(*f)) return DDERR_INVALIDPARAMS;
        *f = desc.ddpfPixelFormat;
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE GetCaps(DDSCAPS* c) noexcept override
    {
        if (!c) return DDERR_INVALIDPARAMS;
        *c = desc.ddsCaps;
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE Lock(RECT* rect, DDSURFACEDESC* d, DWORD flags,
                                   HANDLE event) noexcept override
    {
        Guard lock(raster);
        if (locked) return DDERR_SURFACEBUSY;
        if (event || (flags & ~(DDLOCK_WAIT | DDLOCK_DONOTWAIT | DDLOCK_READONLY | DDLOCK_WRITEONLY |
                                DDLOCK_NOSYSLOCK)))
            return DDERR_UNSUPPORTED;
        if ((flags & DDLOCK_READONLY) && (flags & DDLOCK_WRITEONLY)) return DDERR_INVALIDPARAMS;
        if (rect && !valid(*rect)) return DDERR_INVALIDRECT;
        if (describe_surface(d) != DD_OK) return DDERR_INVALIDPARAMS;
        locked = rect ? ptr(rect->left, rect->top) : pixels.data();
#ifdef __APPLE__
        ra2::gpu::touch(locked);
#endif
        readonly = flags & DDLOCK_READONLY;
        d->lpSurface = locked;
        d->dwFlags |= DDSD_LPSURFACE;
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE Unlock(void* address) noexcept override
    {
        Guard lock(raster);
        if (!locked) return DDERR_NOTLOCKED;
        if (address && address != locked) return DDERR_INVALIDPARAMS;
        locked = nullptr;
        if (readonly) return DD_OK;
        if (primary() && cursor_pixels) {
            if (cursor_pixels->w <= 0 || cursor_pixels->h <= 0) return DD_OK;
            if (frame_depth && !immediate && !damage.full && this == last_frame) {
                damage.include_cursor(*cursor_pixels, desc.dwWidth, desc.dwHeight);
                return present(true);
            }
        }
        return present();
    }
    HRESULT STDMETHODCALLTYPE GetBltStatus(DWORD flags) noexcept override
    {
        Guard lock(raster);
        if (flags == DDGBS_ISBLTDONE) return DD_OK;
        if (flags != DDGBS_CANBLT) return DDERR_INVALIDPARAMS;
        return locked ? DDERR_WASSTILLDRAWING : DD_OK;
    }
    HRESULT STDMETHODCALLTYPE SetClipper(IDirectDrawClipper* c) noexcept override
    {
        Guard lock(raster);
        auto* next = dynamic_cast<WindowClipper*>(c);
        if (c && !next) return DDERR_UNSUPPORTED;
        if (next) next->AddRef();
        if (clipper) clipper->Release();
        clipper = next;
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE GetClipper(IDirectDrawClipper** c) noexcept override
    {
        if (!c) return DDERR_INVALIDPARAMS;
        Guard lock(raster);
        *c = clipper;
        if (!clipper) return DDERR_NOCLIPPERATTACHED;
        clipper->AddRef();
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE SetColorKey(DWORD flags, DDCOLORKEY* k) noexcept override
    {
        Guard lock(raster);
        DWORD which = flags & ~DDCKEY_COLORSPACE;
        if (which != DDCKEY_SRCBLT && which != DDCKEY_DESTBLT) return DDERR_UNSUPPORTED;
        auto& key = which == DDCKEY_SRCBLT ? source_key : dest_key;
        if (!k)
            key.reset();
        else {
            DDCOLORKEY value = *k;
            if (!(flags & DDCKEY_COLORSPACE)) value.dwColorSpaceHighValue = value.dwColorSpaceLowValue;
            if (!valid_key(value)) return DDERR_INVALIDPARAMS;
            key = value;
        }
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE GetColorKey(DWORD flags, DDCOLORKEY* k) noexcept override
    {
        Guard lock(raster);
        if (!k) return DDERR_INVALIDPARAMS;
        if (flags != DDCKEY_SRCBLT && flags != DDCKEY_DESTBLT) return DDERR_UNSUPPORTED;
        const auto& key = flags == DDCKEY_SRCBLT ? source_key : dest_key;
        if (!key) return DDERR_NOCOLORKEY;
        *k = *key;
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE Blt(RECT*, IDirectDrawSurface*, RECT*, DWORD, DDBLTFX*) noexcept override;
    HRESULT STDMETHODCALLTYPE BltFast(DWORD, DWORD, IDirectDrawSurface*, RECT*, DWORD) noexcept override;

    HRESULT STDMETHODCALLTYPE GetAttachedSurface(DDSCAPS* caps,
                                                 IDirectDrawSurface** result) noexcept override
    {
        if (!result || !caps) return DDERR_INVALIDPARAMS;
        *result = nullptr;
        if (!back || caps->dwCaps != DDSCAPS_BACKBUFFER) return DDERR_NOTFOUND;
        back->AddRef();
        *result = back;
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE Flip(IDirectDrawSurface* target, DWORD flags) noexcept override
    {
        Guard lock(raster);
        if (!back) return DDERR_NOTFLIPPABLE;
        if (target && target != back) return DDERR_INVALIDPARAMS;
        if (flags & ~(DDFLIP_WAIT | DDFLIP_DONOTWAIT | DDFLIP_NOVSYNC)) return DDERR_UNSUPPORTED;
        if (locked || back->locked) return DDERR_SURFACEBUSY;
        pixels.swap(back->pixels);
        return present();
    }
    HRESULT STDMETHODCALLTYPE GetFlipStatus(DWORD flags) noexcept override
    {
        Guard lock(raster);
        if (!back) return DDERR_NOTFLIPPABLE;
        if (flags == DDGFS_ISFLIPDONE) return DD_OK;
        if (flags != DDGFS_CANFLIP) return DDERR_INVALIDPARAMS;
        return locked || back->locked ? DDERR_WASSTILLDRAWING : DD_OK;
    }
    // These surfaces live in system memory throughout their lifetime.
    HRESULT STDMETHODCALLTYPE IsLost() noexcept override { return DD_OK; }
    HRESULT STDMETHODCALLTYPE Restore() noexcept override { return DD_OK; }
    HRESULT STDMETHODCALLTYPE GetDC(HDC* dc) noexcept override
    {
        if (dc) *dc = nullptr;
        return DDERR_NOGDI;
    }
    HRESULT STDMETHODCALLTYPE GetPalette(IDirectDrawPalette** p) noexcept override
    {
        if (p) *p = nullptr;
        return DDERR_NOPALETTEATTACHED;
    }
    HRESULT STDMETHODCALLTYPE SetPalette(IDirectDrawPalette*) noexcept override
    {
        return DDERR_NOTPALETTIZED;
    }
    HRESULT STDMETHODCALLTYPE ReleaseDC(HDC) noexcept override { return DDERR_NODC; }
    HRESULT STDMETHODCALLTYPE Initialize(IDirectDraw*, DDSURFACEDESC*) noexcept override
    {
        return DDERR_ALREADYINITIALIZED;
    }
    HRESULT STDMETHODCALLTYPE AddAttachedSurface(IDirectDrawSurface*) noexcept override
    {
        return DDERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE DeleteAttachedSurface(DWORD, IDirectDrawSurface*) noexcept override
    {
        return DDERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE EnumAttachedSurfaces(void*, LPDDENUMSURFACESCALLBACK) noexcept override
    {
        return DDERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE BltBatch(DDBLTBATCH*, DWORD, DWORD) noexcept override
    {
        return DDERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE AddOverlayDirtyRect(RECT*) noexcept override { return DDERR_NOOVERLAYHW; }
    HRESULT STDMETHODCALLTYPE EnumOverlayZOrders(DWORD, void*, LPDDENUMSURFACESCALLBACK) noexcept override
    {
        return DDERR_NOOVERLAYHW;
    }
    HRESULT STDMETHODCALLTYPE GetOverlayPosition(LONG*, LONG*) noexcept override
    {
        return DDERR_NOOVERLAYHW;
    }
    HRESULT STDMETHODCALLTYPE SetOverlayPosition(LONG, LONG) noexcept override
    {
        return DDERR_NOOVERLAYHW;
    }
    HRESULT STDMETHODCALLTYPE UpdateOverlay(RECT*, IDirectDrawSurface*, RECT*, DWORD,
                                            DDOVERLAYFX*) noexcept override
    {
        return DDERR_NOOVERLAYHW;
    }
    HRESULT STDMETHODCALLTYPE UpdateOverlayDisplay(DWORD) noexcept override { return DDERR_NOOVERLAYHW; }
    HRESULT STDMETHODCALLTYPE UpdateOverlayZOrder(DWORD, IDirectDrawSurface*) noexcept override
    {
        return DDERR_NOOVERLAYHW;
    }
};

HRESULT SoftSurface::copy(const RECT& dest, const RECT& visible, SoftSurface& src, const RECT& from,
                          const DDCOLORKEY* skey, const DDCOLORKEY* dkey)
{
    const int sw = from.right - from.left, sh = from.bottom - from.top;
    const auto dw = std::int64_t(dest.right) - dest.left;
    const auto dh = std::int64_t(dest.bottom) - dest.top;
    const int w = visible.right - visible.left, h = visible.bottom - visible.top;
#ifdef __APPLE__
    ra2::gpu::Verify compare;
    if (ra2::gpu::active()) {
        auto key = [](const DDCOLORKEY* k) {
            return k ? ra2::gpu::Key{k->dwColorSpaceLowValue, k->dwColorSpaceHighValue} : ra2::gpu::Key{};
        };
        if (ra2::gpu::copy565(ptr(visible.left, visible.top), desc.lPitch, w, h,
                src.ptr(from.left, from.top), src.desc.lPitch, sw, sh,
                unsigned(std::int64_t(visible.left) - dest.left), unsigned(std::int64_t(visible.top) - dest.top),
                unsigned(dw), unsigned(dh), this == &src, key(skey), key(dkey))) {
            if (!ra2::gpu::verifying()) return present();
        } else ra2::gpu::fallback(ra2::gpu::Family::surface);
    }
#endif
    if (!skey && !dkey && sw == dw && sh == dh) {
        const int sx = from.left + (visible.left - dest.left), sy = from.top + (visible.top - dest.top);
        if (frame_depth && !immediate && !damage.full && this == last_frame && this != &src) {
            for (int y = 0; y < h; ++y)
                damage.copy_row(ptr(visible.left, visible.top + y), src.ptr(sx, sy + y),
                                visible.left, visible.top + y, w);
            return present(true);
        }
        // memmove handles horizontal overlap, bottom-up traversal handles
        // downward scrolling within the same surface.
        bool reverse = this == &src && visible.top > sy;
        for (int i = 0; i < h; i++) {
            int y = reverse ? h - 1 - i : i;
            std::memmove(ptr(visible.left, visible.top + y), src.ptr(sx, sy + y), w * sizeof(Pixel));
        }
        return present();
    }

    // Scaling or keying a surface onto itself must not read already changed pixels.
    std::unique_ptr<Pixel[]> snapshot;
    if (this == &src) {
        snapshot.reset(new (std::nothrow) Pixel[sw * sh]);
        if (!snapshot) return DDERR_OUTOFMEMORY;
        for (int y = 0; y < sh; y++)
            std::copy_n(src.ptr(from.left, from.top + y), sw, snapshot.get() + sw * y);
    }
    for (int y = visible.top; y < visible.bottom; y++) {
        int sy = ((std::int64_t(y) - dest.top) * sh) / dh;
        const auto* line = snapshot ? snapshot.get() + sw * sy : src.ptr(from.left, from.top + sy);
        auto* out = ptr(visible.left, y);
        for (int x = visible.left; x < visible.right; ++x, ++out) {
            int sx = ((std::int64_t(x) - dest.left) * sw) / dw;
            Pixel value = line[sx];
            if ((!skey || !includes(*skey, value)) && (!dkey || includes(*dkey, *out))) *out = value;
        }
    }
    return present();
}

HRESULT STDMETHODCALLTYPE SoftSurface::Blt(RECT* dst, IDirectDrawSurface* source, RECT* src_rect,
                                           DWORD flags, DDBLTFX* fx) noexcept
{
    Guard lock(raster);
    if (locked) return DDERR_SURFACEBUSY;
    if (flags & ~(DDBLT_WAIT | DDBLT_DONOTWAIT | DDBLT_COLORFILL | DDBLT_KEYSRC | DDBLT_KEYSRCOVERRIDE |
                  DDBLT_KEYDEST | DDBLT_KEYDESTOVERRIDE))
        return DDERR_UNSUPPORTED;
    if ((flags & DDBLT_WAIT) && (flags & DDBLT_DONOTWAIT)) return DDERR_INVALIDPARAMS;
    if ((flags & (DDBLT_COLORFILL | DDBLT_KEYSRCOVERRIDE | DDBLT_KEYDESTOVERRIDE)) &&
        (!fx || fx->dwSize != sizeof(*fx)))
        return DDERR_INVALIDPARAMS;

    RECT dest = dst ? *dst : bounds();
    RECT visible = dest;
    if (dest.left >= dest.right || dest.top >= dest.bottom) return DDERR_INVALIDRECT;
    if (!valid(dest)) {
        if (!clipper) return DDERR_INVALIDRECT;
        HWND window = nullptr;
        if (clipper->GetHWnd(&window) != DD_OK) return DDERR_NOCLIPLIST;
        visible.left = std::max<LONG>(dest.left, 0);
        visible.top = std::max<LONG>(dest.top, 0);
        visible.right = std::min(dest.right, bounds().right);
        visible.bottom = std::min(dest.bottom, bounds().bottom);
    }
    if (flags & DDBLT_COLORFILL) {
        if (source || src_rect || flags & ~(DDBLT_COLORFILL | DDBLT_WAIT | DDBLT_DONOTWAIT))
            return DDERR_INVALIDPARAMS;
        if (!valid(visible)) return DD_OK;
#ifdef __APPLE__
        ra2::gpu::Verify compare;
        if (ra2::gpu::active()) {
            if (ra2::gpu::fill(ptr(visible.left, visible.top), desc.lPitch, 2,
                    visible.right - visible.left, visible.bottom - visible.top, fx->dwFillColor)) {
                if (!ra2::gpu::verifying()) return present();
            } else ra2::gpu::fallback(ra2::gpu::Family::surface);
        }
#endif
        for (int y = visible.top; y < visible.bottom; ++y)
            std::fill_n(ptr(visible.left, y), visible.right - visible.left,
                        static_cast<Pixel>(fx->dwFillColor));
        return present();
    }

    auto* src = dynamic_cast<SoftSurface*>(source);
    if (!src) return DDERR_INVALIDPARAMS;
    if (src->locked) return DDERR_SURFACEBUSY;
    auto from = src_rect ? *src_rect : src->bounds();
    if (!src->valid(from)) return DDERR_INVALIDRECT;
    if (((flags & DDBLT_KEYSRC) && (flags & DDBLT_KEYSRCOVERRIDE)) ||
        ((flags & DDBLT_KEYDEST) && (flags & DDBLT_KEYDESTOVERRIDE)))
        return DDERR_INVALIDPARAMS;
    if (((flags & DDBLT_KEYSRC) && !src->source_key) || ((flags & DDBLT_KEYDEST) && !dest_key))
        return DDERR_NOCOLORKEY;
    const DDCOLORKEY* skey = (flags & DDBLT_KEYSRCOVERRIDE) ? &fx->ddckSrcColorkey
                             : (flags & DDBLT_KEYSRC)       ? &*src->source_key
                                                            : nullptr;
    const DDCOLORKEY* dkey = (flags & DDBLT_KEYDESTOVERRIDE) ? &fx->ddckDestColorkey
                             : (flags & DDBLT_KEYDEST)       ? &*dest_key
                                                             : nullptr;
    if ((skey && !valid_key(*skey)) || (dkey && !valid_key(*dkey))) return DDERR_INVALIDPARAMS;
    if (!valid(visible)) return DD_OK;
    return copy(dest, visible, *src, from, skey, dkey);
}

HRESULT STDMETHODCALLTYPE SoftSurface::BltFast(DWORD x, DWORD y, IDirectDrawSurface* source, RECT* rect,
                                               DWORD flags) noexcept
{
    Guard lock(raster);
    if (clipper) return DDERR_BLTFASTCANTCLIP;
    auto* src = dynamic_cast<SoftSurface*>(source);
    if (!src) return DDERR_INVALIDPARAMS;
    if (flags & ~(DDBLTFAST_WAIT | DDBLTFAST_DONOTWAIT | DDBLTFAST_SRCCOLORKEY | DDBLTFAST_DESTCOLORKEY))
        return DDERR_UNSUPPORTED;
    auto from = rect ? *rect : src->bounds();
    if (x >= desc.dwWidth || y >= desc.dwHeight || !src->valid(from)) return DDERR_INVALIDRECT;
    RECT dst = {static_cast<LONG>(x), static_cast<LONG>(y), 0, 0};
    dst.right = dst.left + from.right - from.left;
    dst.bottom = dst.top + from.bottom - from.top;
    DWORD ops = 0;
    if (flags & DDBLTFAST_WAIT) ops |= DDBLT_WAIT;
    if (flags & DDBLTFAST_DONOTWAIT) ops |= DDBLT_DONOTWAIT;
    if (flags & DDBLTFAST_SRCCOLORKEY) ops |= DDBLT_KEYSRC;
    if (flags & DDBLTFAST_DESTCOLORKEY) ops |= DDBLT_KEYDEST;
    return Blt(&dst, source, &from, ops, nullptr);
}

class Device final : public IDirectDraw, public IDirectDraw2
{
    std::atomic<ULONG> refs{1};
    std::shared_ptr<Pool> pool = std::make_shared<Pool>();
    DWORD width = output.width, height = output.height;
    bool exclusive = false;

    // An ordinary window may already be fullscreen via Alt+Enter. Only
    // restore a window whose mode was selected by DirectDraw itself.
    bool set_exclusive(bool requested)
    {
        // Alt+Enter may have taken an exclusive window out of fullscreen
        // since the last DirectDraw call. Reapply a fresh exclusive request.
        if (!requested && !exclusive) return true;
        if (output.fullscreen && !output.fullscreen(output.userdata, requested)) return false;
        exclusive = requested;
        return true;
    }

    HRESULT caps(DDCAPS* out) const
    {
        if (!out) return DD_OK;
        const DWORD size = out->dwSize;
        if (size != sizeof(DDCAPS_DX3) && size != sizeof(DDCAPS_DX5) && size != sizeof(DDCAPS_DX6) &&
            size != sizeof(DDCAPS_DX7))
            return DDERR_INVALIDPARAMS;
        DDCAPS_DX7 c{};
        c.dwSize = size;
        c.dwCaps = DDCAPS_NOHARDWARE | DDCAPS_BLT | DDCAPS_BLTCOLORFILL | DDCAPS_BLTSTRETCH |
                   DDCAPS_COLORKEY | DDCAPS_CANBLTSYSMEM | DDCAPS_CANCLIP | DDCAPS_CANCLIPSTRETCHED;
        c.dwCKeyCaps = DDCKEYCAPS_SRCBLT | DDCKEYCAPS_SRCBLTCLRSPACE | DDCKEYCAPS_DESTBLT |
                       DDCKEYCAPS_DESTBLTCLRSPACE;
        c.dwFXCaps =
            DDFXCAPS_BLTSHRINKX | DDFXCAPS_BLTSHRINKY | DDFXCAPS_BLTSTRETCHX | DDFXCAPS_BLTSTRETCHY;
        c.dwVidMemTotal = Pool::capacity;
        c.dwVidMemFree = pool->available();
        c.ddsOldCaps.dwCaps = c.ddsCaps.dwCaps = DDSCAPS_SYSTEMMEMORY | DDSCAPS_PRIMARYSURFACE |
                                                 DDSCAPS_OFFSCREENPLAIN | DDSCAPS_COMPLEX | DDSCAPS_FLIP |
                                                 DDSCAPS_BACKBUFFER;
        // The engine uses DX3 and explicitly passes dwSize=0x13c from init.cpp.
        std::memcpy(out, &c, size);
        return DD_OK;
    }

  public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** result) noexcept override
    {
        if (!result) return E_POINTER;
        *result = nullptr;
        if (id == IID_IDirectDraw || id == __uuidof(IUnknown))
            *result = static_cast<IDirectDraw*>(this);
        else if (id == IID_IDirectDraw2)
            *result = static_cast<IDirectDraw2*>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() noexcept override
    {
        ULONG n = --refs;
        if (!n) delete this;
        return n;
    }
    ~Device()
    {
        Guard lock(raster);
        set_exclusive(false);
    }
    HRESULT STDMETHODCALLTYPE GetCaps(DDCAPS* driver, DDCAPS* emulated) noexcept override
    {
        if (!driver && !emulated) return DDERR_INVALIDPARAMS;
        Guard lock(raster);
        HRESULT result = caps(driver);
        return result == DD_OK ? caps(emulated) : result;
    }
    HRESULT STDMETHODCALLTYPE GetAvailableVidMem(DDSCAPS* caps, DWORD* total,
                                                 DWORD* free) noexcept override
    {
        if (!total && !free) return DDERR_INVALIDPARAMS;
        if (caps &&
            caps->dwCaps & ~(DDSCAPS_SYSTEMMEMORY | DDSCAPS_OFFSCREENPLAIN | DDSCAPS_PRIMARYSURFACE))
            return DDERR_INVALIDCAPS;
        Guard lock(raster);
        if (total) *total = Pool::capacity;
        if (free) *free = pool->available();
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE SetCooperativeLevel(HWND window, DWORD flags) noexcept override
    {
        if (flags != DDSCL_NORMAL && flags != (DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN))
            return DDERR_UNSUPPORTED;
        if (flags != DDSCL_NORMAL && !window) return DDERR_NOHWND;
        Guard lock(raster);
        if (!set_exclusive(flags != DDSCL_NORMAL)) return DDERR_GENERIC;
        if (!pool->primary && flags == DDSCL_NORMAL) {
            width = output.width;
            height = output.height;
        }
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE SetDisplayMode(DWORD w, DWORD h, DWORD bpp) noexcept override
    {
        Guard lock(raster);
        if (!valid_size(w, h) || bpp != 16) return DDERR_INVALIDMODE;
        if (pool->primary && (w != width || h != height)) return DDERR_SURFACEBUSY;
        width = w;
        height = h;
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE SetDisplayMode(DWORD w, DWORD h, DWORD bpp, DWORD refresh,
                                             DWORD flags) noexcept override
    {
        Guard lock(raster);
        if (flags || (refresh && refresh != output.frequency())) return DDERR_UNSUPPORTED;
        return SetDisplayMode(w, h, bpp);
    }
    HRESULT STDMETHODCALLTYPE RestoreDisplayMode() noexcept override
    {
        Guard lock(raster);
        if (pool->primary && (width != output.width || height != output.height)) return DDERR_SURFACEBUSY;
        if (!set_exclusive(false)) return DDERR_GENERIC;
        return SetDisplayMode(output.width, output.height, 16);
    }
    HRESULT STDMETHODCALLTYPE GetDisplayMode(DDSURFACEDESC* desc) noexcept override
    {
        if (!desc || desc->dwSize != sizeof(*desc)) return DDERR_INVALIDPARAMS;
        Guard lock(raster);
        *desc = describe(width, height);
        desc->dwFlags |= DDSD_REFRESHRATE;
        desc->dwRefreshRate = output.frequency();
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE EnumDisplayModes(DWORD flags, DDSURFACEDESC* filter, void* user,
                                               LPDDENUMMODESCALLBACK cb) noexcept override
    {
        if (flags & ~DDEDM_REFRESHRATES) return DDERR_UNSUPPORTED;
        if (!cb || (filter && filter->dwSize != sizeof(*filter))) return DDERR_INVALIDPARAMS;
        if (filter && filter->dwFlags & ~(DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | DDSD_REFRESHRATE))
            return DDERR_UNSUPPORTED;
        Guard lock(raster);
        const auto rate = output.frequency();
        if (filter && (filter->dwFlags & DDSD_REFRESHRATE) && filter->dwRefreshRate != rate) return DD_OK;
        auto send = [&](DWORD w, DWORD h) {
            if (filter &&
                (((filter->dwFlags & DDSD_WIDTH) && w != filter->dwWidth) ||
                 ((filter->dwFlags & DDSD_HEIGHT) && h != filter->dwHeight) ||
                 ((filter->dwFlags & DDSD_PIXELFORMAT) && filter->ddpfPixelFormat.dwRGBBitCount != 16)))
                return true;
            auto d = describe(w, h);
            if (flags & DDEDM_REFRESHRATES) {
                d.dwFlags |= DDSD_REFRESHRATE;
                d.dwRefreshRate = rate;
            }
            return cb(&d, user) != DDENUMRET_CANCEL;
        };
        bool listed = false;
        for (const auto& mode : ra2::ddraw::modes) {
            listed |= mode[0] == width && mode[1] == height;
            if (!send(mode[0], mode[1])) return DD_OK;
        }
        if (!listed) send(width, height);
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE CreateSurface(DDSURFACEDESC* request, IDirectDrawSurface** result,
                                            IUnknown* outer) noexcept override
    {
        if (!result) return DDERR_INVALIDPARAMS;
        *result = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        if (!request || request->dwSize != sizeof(*request)) return DDERR_INVALIDPARAMS;
        auto flags = request->dwFlags;
        if (flags & ~(DDSD_CAPS | DDSD_WIDTH | DDSD_HEIGHT | DDSD_PIXELFORMAT | DDSD_BACKBUFFERCOUNT |
                      DDSD_CKSRCBLT | DDSD_CKDESTBLT))
            return DDERR_UNSUPPORTED;
        if (((flags & DDSD_CKSRCBLT) && !valid_key(request->ddckCKSrcBlt)) ||
            ((flags & DDSD_CKDESTBLT) && !valid_key(request->ddckCKDestBlt)))
            return DDERR_INVALIDPARAMS;
        if ((flags & DDSD_PIXELFORMAT) && !matches(request->ddpfPixelFormat))
            return DDERR_INVALIDPIXELFORMAT;
        DWORD caps = (flags & DDSD_CAPS) ? request->ddsCaps.dwCaps : 0;
        if (caps & (DDSCAPS_3DDEVICE | DDSCAPS_TEXTURE | DDSCAPS_ZBUFFER)) return DDERR_NO3D;
        if (caps & ~(DDSCAPS_PRIMARYSURFACE | DDSCAPS_OFFSCREENPLAIN | DDSCAPS_SYSTEMMEMORY |
                     DDSCAPS_FLIP | DDSCAPS_COMPLEX))
            return DDERR_INVALIDCAPS;
        const bool primary = caps & DDSCAPS_PRIMARYSURFACE;
        const bool flip = (caps & DDSCAPS_FLIP) != 0;
        if (flip != bool(caps & DDSCAPS_COMPLEX) || flip != bool(flags & DDSD_BACKBUFFERCOUNT) ||
            (flip && (!primary || request->dwBackBufferCount != 1)))
            return DDERR_INVALIDCAPS;
        Guard lock(raster);
        if (primary && pool->primary) return DDERR_PRIMARYSURFACEALREADYEXISTS;
        if (primary && ((caps & DDSCAPS_OFFSCREENPLAIN) || (flags & (DDSD_WIDTH | DDSD_HEIGHT))))
            return DDERR_INVALIDCAPS;
        if (!primary && (!(flags & DDSD_WIDTH) || !(flags & DDSD_HEIGHT))) return DDERR_INVALIDPARAMS;
        DWORD w = primary ? width : request->dwWidth;
        DWORD h = primary ? height : request->dwHeight;
        if (!valid_size(w, h)) return DDERR_INVALIDPARAMS;
        if (stride(w) * h * sizeof(Pixel) > pool->available() / (flip ? 2 : 1))
            return DDERR_OUTOFVIDEOMEMORY;
        caps |= primary ? DDSCAPS_VISIBLE : DDSCAPS_OFFSCREENPLAIN;
        if (flip) caps |= DDSCAPS_FRONTBUFFER;
        try {
            auto surface = std::make_unique<SoftSurface>(pool, w, h, caps);
            if (flags & DDSD_CKSRCBLT) surface->source_key = request->ddckCKSrcBlt;
            if (flags & DDSD_CKDESTBLT) surface->dest_key = request->ddckCKDestBlt;
            if (flip) {
                surface->back = new SoftSurface(pool, w, h, DDSCAPS_BACKBUFFER | DDSCAPS_FLIP);
                surface->desc.dwFlags |= DDSD_BACKBUFFERCOUNT;
                surface->desc.dwBackBufferCount = 1;
            }
            *result = surface.release();
            return DD_OK;
        } catch (const std::bad_alloc&) {
            return DDERR_OUTOFMEMORY;
        }
    }
    HRESULT STDMETHODCALLTYPE CreateClipper(DWORD flags, IDirectDrawClipper** c,
                                            IUnknown* outer) noexcept override
    {
        return DirectDrawCreateClipper(flags, c, outer);
    }
    HRESULT STDMETHODCALLTYPE CreatePalette(DWORD, PALETTEENTRY*, IDirectDrawPalette** p,
                                            IUnknown*) noexcept override
    {
        if (p) *p = nullptr;
        return DDERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE Compact() noexcept override { return DDERR_UNSUPPORTED; }
    HRESULT STDMETHODCALLTYPE DuplicateSurface(IDirectDrawSurface*,
                                               IDirectDrawSurface**) noexcept override
    {
        return DDERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE EnumSurfaces(DWORD, DDSURFACEDESC*, void*,
                                           LPDDENUMSURFACESCALLBACK) noexcept override
    {
        return DDERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE FlipToGDISurface() noexcept override { return DDERR_NOGDI; }
    HRESULT STDMETHODCALLTYPE GetGDISurface(IDirectDrawSurface**) noexcept override
    {
        return DDERR_NOGDI;
    }
    HRESULT STDMETHODCALLTYPE GetFourCCCodes(DWORD*, DWORD*) noexcept override
    {
        return DDERR_UNSUPPORTED;
    }
    HRESULT STDMETHODCALLTYPE GetMonitorFrequency(DWORD* hz) noexcept override
    {
        if (!hz) return DDERR_INVALIDPARAMS;
        Guard lock(raster);
        *hz = output.frequency();
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE GetScanLine(DWORD* line) noexcept override
    {
        if (!line) return DDERR_INVALIDPARAMS;
        Guard lock(raster);
        const Refresh timing(output.hz);
        const auto phase = timing.phase();
        if (phase >= timing.active) return DDERR_VERTICALBLANKINPROGRESS;
        *line = (phase * height) / timing.active;
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE GetVerticalBlankStatus(BOOL* blank) noexcept override
    {
        if (!blank) return DDERR_INVALIDPARAMS;
        Guard lock(raster);
        const Refresh timing(output.hz);
        *blank = timing.phase() >= timing.active;
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE WaitForVerticalBlank(DWORD flags, HANDLE) noexcept override
    {
        if (flags == DDWAITVB_BLOCKBEGINEVENT) return DDERR_UNSUPPORTED;
        if (flags != DDWAITVB_BLOCKBEGIN && flags != DDWAITVB_BLOCKEND) return DDERR_INVALIDPARAMS;
        float hz;
        {
            Guard lock(raster);
            hz = output.hz;
        }
        Refresh(hz).wait(flags == DDWAITVB_BLOCKBEGIN);
        return DD_OK;
    }
    HRESULT STDMETHODCALLTYPE Initialize(GUID*) noexcept override { return DDERR_ALREADYINITIALIZED; }
};
} // namespace

ra2::ddraw::CursorPixels::CursorPixels(Ra2Region region) : bounds(region), previous(cursor_pixels)
{
    cursor_pixels = &bounds;
}

ra2::ddraw::CursorPixels::~CursorPixels()
{
    cursor_pixels = previous;
}

ra2::ddraw::ImmediateFrames::ImmediateFrames()
{
    Guard lock(raster);
    ++immediate;
    damage.full = true;
}

ra2::ddraw::ImmediateFrames::~ImmediateFrames()
{
    Guard lock(raster);
    --immediate;
}

extern "C" void ra2_ddraw_begin_frame()
{
    Guard lock(raster);
    if (!frame_depth++) damage = {};
}

extern "C" int ra2_ddraw_end_frame()
{
    return SoftSurface::finish_frame();
}

extern "C" void ra2_ddraw_set_refresh(float hz)
{
    Guard lock(raster);
    output.hz = hz >= 1 && hz <= 1000 ? hz : 60;
}

extern "C" int ra2_ddraw_set_output(int width, int height, Ra2Present present, Ra2Fullscreen fullscreen, void* userdata)
{
    Guard lock(raster);
    if (!width && !height && !present && !fullscreen && !userdata)
        output = {};
    else if (valid_size(width, height))
        output = {static_cast<DWORD>(width), static_cast<DWORD>(height), present, fullscreen, userdata, output.hz};
    else
        return 0;
    last_frame = pending = nullptr;
    return 1;
}

extern "C" HRESULT WINAPI DirectDrawCreate(GUID* guid, IDirectDraw** result, IUnknown* outer)
{
    if (!result) return DDERR_INVALIDPARAMS;
    *result = nullptr;
    if (outer) return CLASS_E_NOAGGREGATION;
    if (guid == reinterpret_cast<GUID*>(DDCREATE_HARDWAREONLY)) return DDERR_NODIRECTDRAWHW;
    if (guid && guid != reinterpret_cast<GUID*>(DDCREATE_EMULATIONONLY))
        return DDERR_INVALIDDIRECTDRAWGUID;
    Guard lock(raster);
    try {
        *result = new Device;
        return DD_OK;
    } catch (const std::bad_alloc&) {
        return DDERR_OUTOFMEMORY;
    }
}

extern "C" HRESULT WINAPI DirectDrawCreateClipper(DWORD flags, IDirectDrawClipper** clipper,
                                                  IUnknown* outer)
{
    if (!clipper) return DDERR_INVALIDPARAMS;
    *clipper = nullptr;
    if (outer) return CLASS_E_NOAGGREGATION;
    if (flags) return DDERR_UNSUPPORTED;
    *clipper = new (std::nothrow) WindowClipper;
    return *clipper ? DD_OK : DDERR_OUTOFMEMORY;
}
