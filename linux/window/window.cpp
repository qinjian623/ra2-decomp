// SPDX-License-Identifier: GPL-3.0-or-later
#include "internal.h"
#include "wayland_shm.h"
#include "capture.h"
#include "ra2_ddraw.h"
#include "frame_upload.h"
#include "warp.h"
#ifdef __APPLE__
#include "metal.h"
#endif
#include "resource_ids.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace ra2::window {
Desktop& desktop()
{
    static Desktop instance;
    return instance;
}

std::shared_ptr<Window> find(HWND h)
{
    auto& windows = desktop().windows;
    auto i = windows.find(h);
    return i == windows.end() ? nullptr : i->second;
}

namespace {
#ifdef __linux__
wayland::Screen shared_screen;

bool software_wayland()
{
    if (std::strcmp(driver(), "wayland")) return false;
    const char* requested = SDL_GetHint(SDL_HINT_RENDER_DRIVER);
    if (requested && *requested) return !std::strcmp(requested, "software");
    const char* force = SDL_getenv("LIBGL_ALWAYS_SOFTWARE");
    return force && (!std::strcmp(force, "1") || !SDL_strcasecmp(force, "true"));
}
#endif
} // namespace

bool initialize()
{
    auto& d = desktop();
    if (!d.initialized) {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
            std::fprintf(stderr, "SDL video: %s\n", SDL_GetError());
            return false;
        }
        d.initialized = true;
#ifdef __linux__
        // Keep one reference to EGL until shutdown for accelerated windows.
        // A shared-memory window has no use for GL, even on first startup.
        const char* renderer = SDL_GetHint(SDL_HINT_RENDER_DRIVER);
        if (!std::strcmp(driver(), "wayland") && !software_wayland() &&
            (!renderer || !std::strncmp(renderer, "opengl", 6))) {
            d.wayland_gl = SDL_GL_LoadLibrary(nullptr);
        }
#endif
    }
    return true;
}

namespace {
constexpr char trial_fullscreen[] = "RA2_TRIAL_FULLSCREEN";
const unsigned short* panel;
int panel_width, panel_height;
SDL_Texture* panel_texture;
Guide guide;
void* guide_data;

bool draw_panel(Desktop& d, SDL_ScaleMode mode)
{
    if (!panel || d.width < panel_width || d.height != panel_height) return true;
    if (!panel_texture) {
        auto* texture = SDL_CreateTexture(d.renderer, SDL_PIXELFORMAT_RGB565,
                                          SDL_TEXTUREACCESS_STREAMING, panel_width, panel_height);
        if (!texture) return false;
        panel_texture = texture;
    }
    const SDL_FRect area{float(d.width - panel_width), 0, float(panel_width), float(panel_height)};
    return SDL_SetTextureScaleMode(panel_texture, mode) &&
           SDL_UpdateTexture(panel_texture, nullptr, panel, panel_width * 2) &&
           SDL_RenderTexture(d.renderer, panel_texture, nullptr, &area);
}
} // namespace

void set_guide(Guide draw, void* data)
{
    // A trial panel sets its marker on every draw. The panel and map are
    // already presented together, so only a change of owner needs a refresh.
    if (guide == draw && guide_data == data) return;
    guide = draw;
    guide_data = data;
    desktop().refresh = true;
}

bool set_panel(const unsigned short* pixels, int width, int height)
{
    if (pixels && (width <= 0 || height <= 0 || width > 4096 || height > 4096)) return false;
    if (panel_texture && (!pixels || width != panel_width || height != panel_height)) {
        SDL_DestroyTexture(panel_texture);
        panel_texture = nullptr;
    }
    panel = pixels;
    panel_width = width;
    panel_height = height;
    desktop().refresh = true;
    return true;
}

bool render_frame()
{
    auto& d = desktop();
    if (!d.renderer || !SDL_IsMainThread() || !SDL_RenderClear(d.renderer)) return false;
    // A 960x640 preview in an 800x600 menu loses entire strokes of
    // small text with nearest-neighbour sampling. Filter only when
    // shrinking. At native size and above keep the pixel edges sharp.
    int width, height;
    if (const auto* target = SDL_GetRenderTarget(d.renderer)) {
        width = target->w;
        height = target->h;
    } else if (!SDL_GetRenderOutputSize(d.renderer, &width, &height)) return false;
    const auto mode = width < d.width || height < d.height ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST;
    if (d.texture && (!SDL_SetTextureScaleMode(d.texture, mode) ||
                      !SDL_RenderTexture(d.renderer, d.texture, nullptr, nullptr))) return false;
    if (guide) guide(d.renderer, guide_data);
    // Retain DirectDraw's last frame while paused. The lobby can also
    // fill the display before the first game texture has been created.
    if (!draw_panel(d, mode)) return false;
    draw_controls();
    return true;
}

bool capture_frame(std::vector<unsigned short>& pixels, int& width, int& height)
{
    auto& d = desktop();
    if (!d.renderer || !SDL_IsMainThread() || d.width < 1 || d.height < 1 ||
        d.width > 4096 || d.height > 4096) return false;
    width = d.width;
    height = d.height;
    pixels.resize(width * height);
    // The sidebar, placement guide and results can be separate from the
    // DirectDraw texture. Draw them to a private target, never the desktop.
    auto* target = SDL_CreateTexture(d.renderer, SDL_PIXELFORMAT_ARGB8888,
                                     SDL_TEXTUREACCESS_TARGET, width, height);
    if (!target) return false;
    auto* old = SDL_GetRenderTarget(d.renderer);
    auto* image = SDL_SetRenderTarget(d.renderer, target) && render_frame()
                    ? SDL_RenderReadPixels(d.renderer, nullptr) : nullptr;
    const bool restored = SDL_SetRenderTarget(d.renderer, old);
    SDL_DestroyTexture(target);
    if (!image) return false;
    const bool ok = restored && image->w == width && image->h == height &&
                    SDL_ConvertPixels(width, height, image->format, image->pixels, image->pitch,
                                      SDL_PIXELFORMAT_RGB565, pixels.data(), width * 2);
    SDL_DestroySurface(image);
    return ok;
}

#ifdef __APPLE__
static PresentProbe present_probe;
static void* probe_object;
void set_present_probe(PresentProbe probe, void* object)
{
    present_probe = probe;
    probe_object = object;
}
#endif

bool repaint()
{
    if (!render_frame()) return false;
    auto& d = desktop();
    d.refresh = false;
    if (!SDL_RenderPresent(d.renderer)) return false;
#ifdef __APPLE__
    if (present_probe) present_probe(probe_object, SDL_GetTicksNS());
#endif
#ifdef __linux__
    if (shared_screen) return shared_screen.show(d.refresh);
#endif
    return true;
}

void refresh_controls()
{
    auto& d = desktop();
    if (d.refresh && !d.locked) repaint();
}

bool to_window(float x, float y, float* px, float* py)
{
    auto& d = desktop();
    if (!d.renderer || !SDL_IsMainThread()) return false;
#ifdef __linux__
    if (shared_screen) return shared_screen.to_window(x, y, px, py);
#endif
    return SDL_RenderCoordinatesToWindow(d.renderer, x, y, px, py);
}

bool from_window(float x, float y, float* px, float* py)
{
    auto& d = desktop();
    if (!d.renderer || !SDL_IsMainThread()) return false;
#ifdef __linux__
    if (shared_screen) return shared_screen.from_window(x, y, px, py);
#endif
    return SDL_RenderCoordinatesFromWindow(d.renderer, x, y, px, py);
}

namespace {
BattleInput battle_input = nullptr;
bool mouse_grabbed = false;
}

void update_mouse_grab(bool resized)
{
    auto& d = desktop();
    if (!d.sdl || !SDL_IsMainThread()) return;
    const bool wanted = !d.offscreen && battle_input && d.input_active && !d.suspended && !d.modal && battle_input();
    if (!wanted && !mouse_grabbed) return;
    if (!wanted) {
        SDL_SetWindowMouseRect(d.sdl, nullptr);
        SDL_SetWindowMouseGrab(d.sdl, false);
        mouse_grabbed = false;
        return;
    }
    if (mouse_grabbed && !resized) return;

    // In a letterboxed window the physical edge isn't the edge of the map.
    // SDL's mouse rectangle uses window coordinates, including on HiDPI.
    float left, top, right, bottom;
    int w, h;
    SDL_Rect clip{};
    if (SDL_GetWindowSize(d.sdl, &w, &h) && w > 0 && h > 0 &&
        to_window(0, 0, &left, &top) &&
        to_window(float(d.width), float(d.height), &right, &bottom)) {
        clip.x = std::clamp(int(SDL_ceilf(left)), 0, w - 1);
        clip.y = std::clamp(int(SDL_ceilf(top)), 0, h - 1);
        clip.w = std::clamp(int(SDL_floorf(right)), clip.x + 1, w) - clip.x;
        clip.h = std::clamp(int(SDL_floorf(bottom)), clip.y + 1, h) - clip.y;
    }
    SDL_SetWindowMouseRect(d.sdl, clip.w && clip.h ? &clip : nullptr);
    if (!mouse_grabbed) SDL_SetWindowMouseGrab(d.sdl, true);
    mouse_grabbed = true;
}

void set_battle_input(BattleInput active)
{
    battle_input = active;
    update_mouse_grab();
}

void center_if_no_pointer()
{
    auto& d = desktop();
    // The first tactical frame polls GetCursorPos before SDL necessarily
    // reports motion. (0, 0) would immediately start edge scrolling.
    if (d.has_pointer) return;
    POINT pos{d.width / 2, d.height / 2};
    if (d.mouse_held()) {
        // Scroll_AI polls the cursor while dragging. Preserve the edge until
        // release, without changing the signed coordinates queued for controls.
        pos = {d.x.load(), d.y.load()};
        if (!ScreenToClient(d.top, &pos)) return;
        pos.x = std::clamp<LONG>(pos.x, 0, d.width - 1);
        pos.y = std::clamp<LONG>(pos.y, 0, d.height - 1);
    }
    if (!ClientToScreen(d.top, &pos)) return;
    d.x = pos.x;
    d.y = pos.y;
}

static int fullscreen(void*, int enable)
{
    auto& d = desktop();
    if (d.offscreen) return 1;
    return d.sdl && SDL_IsMainThread() && SDL_SetWindowFullscreen(d.sdl, enable != 0);
}

SDL_Process* start_with_display_mode(const char** command, bool (*configure)(SDL_Environment*))
{
    auto* window = desktop().sdl;
    if (!window && !configure) return SDL_CreateProcess(command, false);
    // Alt+Enter can still be pending on the compositor when Play is clicked.
    if (window) SDL_SyncWindow(window);
    const bool full = window && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN);
    // Pass the mode only to this child, including the Python scenario builder.
    auto* env = SDL_CreateEnvironment(true);
    if (!env) return nullptr;
    auto props = SDL_CreateProperties();
    SDL_Process* child = nullptr;
    if (props && (!configure || configure(env)) &&
        (!window || SDL_SetEnvironmentVariable(env, trial_fullscreen, full ? "1" : "0", true)) &&
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ARGS_POINTER, command) &&
        SDL_SetPointerProperty(props, SDL_PROP_PROCESS_CREATE_ENVIRONMENT_POINTER, env))
        child = SDL_CreateProcessWithProperties(props);
    if (props) SDL_DestroyProperties(props);
    SDL_DestroyEnvironment(env);
    return child;
}

static bool set_resolution(Desktop& d, int width, int height)
{
#ifdef __linux__
    if (shared_screen && (width != d.width || height != d.height)) {
        auto* next = shared_screen.resize(width, height);
        if (!next) return false;
        // Destroying a renderer also destroys its textures.
        d.texture = panel_texture = nullptr;
        d.renderer = next;
    }
#endif
    return SDL_SetRenderLogicalPresentation(d.renderer, width, height, SDL_LOGICAL_PRESENTATION_LETTERBOX);
}

static int present(void*, const void* pixels, int width, int height, int pitch,
                   const Ra2Region* regions, int count)
{
    auto& d = desktop();
    if (!d.renderer || !SDL_IsMainThread()) return 0;
    if (width != d.width || height != d.height || !d.texture) {
        if (!set_resolution(d, width, height)) return 0;
        if (d.texture) SDL_DestroyTexture(d.texture);
        d.texture = nullptr;
        d.width = width;
        d.height = height;
        center_if_no_pointer();
    }
    if (!upload_frame(d.renderer, d.texture, width, height, pixels, pitch, regions, count)) return 0;
    if (!repaint()) return 0;
    ++d.shown;
    return 1;
}

void report_renderer()
{
    auto* renderer = desktop().renderer;
    if (!renderer) return;
#ifdef __APPLE__
    const char* device = metal::device_name();
#else
    const char* device = gl_device(renderer);
#endif
    std::printf("ra2: video %s / %s%s%s\n", driver(), SDL_GetRendererName(renderer),
                device ? " / " : "", device ? device : "");
}

const char* driver() { return SDL_GetCurrentVideoDriver(); }
unsigned presentations() { return desktop().shown; }

void close_display()
{
    set_battle_input(nullptr);
    clear_button_images();
    set_guide(nullptr);
    set_panel(nullptr);
    auto& d = desktop();
    ra2_ddraw_set_output(0, 0, nullptr, nullptr, nullptr);
#ifdef __APPLE__
    metal::detach();
#else
    release_warp();
#endif
    if (d.texture) SDL_DestroyTexture(d.texture);
#ifdef __linux__
    if (shared_screen) shared_screen.close();
    else
#endif
    if (d.renderer) SDL_DestroyRenderer(d.renderer);
    if (d.sdl) SDL_DestroyWindow(d.sdl);
    d.texture = nullptr;
    d.renderer = nullptr;
    d.sdl = nullptr;
    d.top = nullptr;
    d.focus = d.active = d.capture = nullptr;
    d.resume_focus = d.resume_active = nullptr;
    d.input_active = true;
    d.has_pointer = false;
    d.saw_focus = d.suspended = d.fullscreen_chord = false;
    d.popup_keys = 0;
    d.game_keys.fill(0);
    d.key_by_scan.fill(0);
    d.game_text = {};
    for (auto& k : d.keys) k.store(0);
    for (auto& k : d.message_keys) k.store(0);
    d.popups.clear();
    d.modal = nullptr;
    d.refresh = false;
}

void update_display_rate()
{
    auto* window = desktop().sdl;
    auto id = window ? SDL_GetDisplayForWindow(window) : 0;
    const auto* mode = id ? SDL_GetCurrentDisplayMode(id) : nullptr;
    ra2_ddraw_set_refresh(mode ? mode->refresh_rate : 0);
}

bool open_display(const char* title, int width, int height)
{
    auto& d = desktop();
    if (!initialize() || d.sdl) return false;
    SDL_WindowFlags flags = SDL_WINDOW_HIDDEN | SDL_WINDOW_RESIZABLE;
#ifdef __APPLE__
    flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
    d.offscreen = metal::testing();
#else
    const bool software = software_wayland();
    // Keep sizes and input in desktop coordinates. With output scaling the
    // GPU needs the full pixel buffer, or a 4K map can be resampled twice.
    if (!software && !std::strcmp(driver(), "wayland")) flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
#endif
    d.sdl = SDL_CreateWindow(title, width, height, flags);
    if (d.sdl) {
#ifdef __APPLE__
        const char* renderer = !std::strcmp(driver(), "cocoa") ? "metal" : nullptr;
        d.renderer = SDL_CreateRenderer(d.sdl, renderer);
        if (renderer && d.renderer && !metal::attach(d.renderer)) {
            std::fprintf(stderr, "ra2: %s\n", SDL_GetError());
            close_display();
            return false;
        }
#else
        if (software) d.renderer = shared_screen.open(d.sdl, width, height);
        if (!d.renderer) d.renderer = SDL_CreateRenderer(d.sdl, nullptr);
        if (!d.renderer && !software && !std::strcmp(driver(), "wayland") && !SDL_GetHint(SDL_HINT_RENDER_DRIVER))
            d.renderer = shared_screen.open(d.sdl, width, height);
#endif
    }
    if (!d.renderer ||
        !SDL_SetRenderLogicalPresentation(d.renderer, width, height, SDL_LOGICAL_PRESENTATION_LETTERBOX) ||
        !ra2_ddraw_set_output(width, height, present, fullscreen, nullptr)) {
        std::fprintf(stderr, "SDL window: %s\n", SDL_GetError());
        close_display();
        return false;
    }
    d.width = width;
    d.height = height;
    d.shown = 0;
    update_display_rate();
    const char* mode = SDL_getenv(trial_fullscreen);
    if (!d.offscreen && mode && !std::strcmp(mode, "1") && !SDL_SetWindowFullscreen(d.sdl, true))
        std::fprintf(stderr, "SDL fullscreen: %s\n", SDL_GetError());
    return true;
}

void shutdown()
{
    auto& d = desktop();
    close_display();
    d.windows.clear();
    clear_gdi();
    d.classes.clear();
    d.timers.clear();
    d.hotkeys.clear();
    d.locked = nullptr;
    d.cursor = nullptr;
    d.cursor_visible = 0;
    if (d.wayland_gl) {
        SDL_GL_UnloadLibrary();
        d.wayland_gl = false;
    }
    if (d.initialized.exchange(false)) SDL_QuitSubSystem(SDL_INIT_VIDEO);
    const std::lock_guard guard(d.queue_mutex);
    d.queue.clear();
}
} // namespace ra2::window

using namespace ra2::window;

ATOM WINAPI RegisterClassA(const WNDCLASSA* info)
{
    if (!info || !info->lpszClassName || !info->lpfnWndProc) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    auto& classes = desktop().classes;
    if (!classes.emplace(info->lpszClassName, *info).second) {
        SetLastError(ERROR_CLASS_ALREADY_EXISTS);
        return 0;
    }
    return static_cast<ATOM>(classes.size());
}

HWND WINAPI CreateWindowExA(DWORD ex, LPCSTR name, LPCSTR title, DWORD style, int x, int y, int w, int h,
                            HWND parent, HMENU menu, HINSTANCE instance, void* param)
{
    if (!name || IS_INTRESOURCE(name)) { SetLastError(ERROR_CANNOT_FIND_WND_CLASS); return nullptr; }
    auto& d = desktop();
    auto it = d.classes.find(name);
    auto owner = find(parent);
    if (parent && !owner) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return nullptr; }
    if (!owner && it == d.classes.end()) { SetLastError(ERROR_CANNOT_FIND_WND_CLASS); return nullptr; }
    const Kind kind = classify(name);
    // Resize_Dialog creates a short-lived, parentless reference dialog while
    // the game's DirectDraw window already owns the SDL display.
    const bool popup = !owner && d.sdl && kind == Kind::dialog;
    if (w == CW_USEDEFAULT || (w <= 0 && !owner)) w = d.width;
    if (h == CW_USEDEFAULT || (h <= 0 && !owner)) h = d.height;
    if (x == CW_USEDEFAULT) x = 0;
    if (y == CW_USEDEFAULT) y = 0;
    if (!title) title = "";
    if (!owner && !popup && !open_display(title, w, h)) { SetLastError(ERROR_NOT_SUPPORTED); return nullptr; }
    auto window = std::make_shared<Window>();
    HWND handle = reinterpret_cast<HWND>(++d.serial * 4 + 1);
    d.windows.emplace(handle, window);
    window->handle = handle;
    window->parent = parent;
    // OwnerDraw::InitializeCtrl compares the returned class name with strcmp.
    window->name = kind == Kind::scroll ? "ScrollBar" : name;
    window->instance = instance;
    window->kind = kind;
    window->title = title;
    window->style = style;
    window->enabled = !(style & WS_DISABLED);
    window->ex = ex;
    window->menu = menu;
    window->rect = {x, y, x+w, y+h};
    if (it != d.classes.end()) window->proc = it->second.lpfnWndProc;
    else if (kind != Kind::window) window->proc = control_proc;
    window->original = window->proc;
    if (owner && kind == Kind::dialog) owner->children.insert(owner->children.begin(), handle);
    else if (owner) owner->children.push_back(handle);
    else if (popup) d.popups.insert(d.popups.begin(), handle);
    else {
        d.top = d.active = d.focus = handle;
        center_if_no_pointer();
    }
    CREATESTRUCTA info{param, instance, menu, parent, h, w, y, x, LONG(style), title, name, ex};
    if (SendMessageA(handle, WM_CREATE, 0, LPARAM(&info)) == -1) {
        DestroyWindow(handle);
        return nullptr;
    }
    if (!find(handle)) return nullptr;
    if (style & WS_VISIBLE) ShowWindow(handle, SW_SHOW);
    return handle;
}

BOOL WINAPI DestroyWindow(HWND h)
{
    auto w = find(h);
    if (!w || w->destroying) return FALSE;
    const bool uncover = w->combo_popup() && IsWindowVisible(h);
    w->destroying = true;
    clear_button_images(h);
    auto& d = desktop();
    if (w->native() && IsWindowVisible(h)) d.refresh = true;
    if (d.top == h) {
        auto popups = d.popups;
        for (HWND popup : popups) DestroyWindow(popup);
    }
    if (d.capture == h) ReleaseCapture();
    if (d.focus == h) SetFocus(w->parent);
    if (d.active == h) d.active = w->parent;
    SendMessageA(h, WM_DESTROY, 0, 0);
    auto children = w->children;
    for (auto child : children) DestroyWindow(child);
    SendMessageA(h, WM_NCDESTROY, 0, 0);
    if (auto owner = find(w->parent)) {
        auto& list = owner->children;
        list.erase(std::remove(list.begin(), list.end(), h), list.end());
        // Engine combo lists are drawn onto the dialog's shared surface.
        // Repaint after removing the list, before displaying the next frame.
        if (uncover && !owner->destroying) InvalidateRect(w->parent, nullptr, FALSE);
    } else if (h != d.top) {
        d.popups.erase(std::remove(d.popups.begin(), d.popups.end(), h), d.popups.end());
    }
    d.timers.erase(std::remove_if(d.timers.begin(), d.timers.end(),
                                 [h](auto& t) { return t.handle == h; }), d.timers.end());
    d.hotkeys.erase(std::remove_if(d.hotkeys.begin(), d.hotkeys.end(),
                                  [h](auto& k) { return k.target == h; }), d.hotkeys.end());
    if (d.locked == h) d.locked = nullptr;
    forget_messages(h);
    d.windows.erase(h);
    if (d.top == h) close_display();
    if (d.focus == h) d.focus = d.top.load();
    if (d.capture == h) d.capture = nullptr;
    return TRUE;
}

HWND WINAPI FindWindowA(LPCSTR name, LPCSTR title)
{
    for (auto& item : desktop().windows) {
        auto& window = *item.second;
        if (!window.parent && (!name || (!IS_INTRESOURCE(name) && !strcasecmp(name, window.name.c_str()))) &&
            (!title || !strcasecmp(title, window.title.c_str()))) return item.first;
    }
    return nullptr;
}

LRESULT WINAPI CallWindowProcA(WNDPROC proc, HWND h, UINT msg, WPARAM w, LPARAM l)
{
    return proc ? proc(h, msg, w, l) : DefWindowProcA(h, msg, w, l);
}

LRESULT WINAPI SendMessageA(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (auto window = find(h)) {
        if (msg == WM_MOUSEWHEEL && window->combo_popup()) {
            // ComboDropWindowHandler keeps a separate scroll position. Let
            // it clamp the row, and keep the wheel here even at either end.
            const short wheel = HIWORD(w);
            if (wheel) {
                const int top = SendMessageA(h, CB_GETTOPINDEX, 0, 0);
                SendMessageA(h, CB_SETTOPINDEX, std::max(0, top + (wheel > 0 ? -3 : 3)), 0);
            }
            return 0;
        }
        if (window->owner_edit && !window->native()) return owner_edit_proc(*window, msg, w, l);
        // Both the message box and briefing use the skinned control's own
        // UTF-16 message. Keep a copy for drawing missing bitmap glyphs.
        if (!window->native() && (window->template_id == IDC_MSGBOX_TEXT || window->briefing_text()) &&
            window->kind == Kind::label && (msg == 0x4b2 || msg == 0x4b4)) {
            window->wide_text = msg == 0x4b2;
            window->title = window->wide_text ? utf8(l) : (l ? reinterpret_cast<const char*>(l) : "");
            changed(*window);
        }
        auto result = CallWindowProcA(window->proc, h, msg, w, l);
        if (!window->native() && (window->kind == Kind::list || window->combo()) && !window->destroying)
            owner_list_message(*window, msg, w, l, result);
        return result;
    }
    return 0;
}

LRESULT WINAPI DefWindowProcA(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    auto window = find(h);
    if (!window) return 0;
    switch (msg) {
    case WM_CLOSE: DestroyWindow(h); break;
    case WM_PAINT: ValidateRect(h, nullptr); break;
    case WM_NCHITTEST: return HTCLIENT;
    case WM_SETREDRAW:
        window->redraw = w != 0;
        if (w) changed(*window);
        break;
    case WM_SETFONT:
        window->extra[WM_SETFONT] = w;
        if (l) changed(*window);
        break;
    case WM_GETFONT: return window->extra[WM_SETFONT];
    case WM_SETTEXT: {
        const auto title = l ? reinterpret_cast<const char*>(l) : "";
        if (h == desktop().top && !SDL_SetWindowTitle(desktop().sdl, title)) return FALSE;
        window->title = title;
        changed(*window);
        return TRUE;
    }
    case WM_GETTEXTLENGTH: return window->title.size();
    case WM_GETTEXT:
        if (w && l) {
            auto n = std::min<size_t>(window->title.size(), w-1);
            while (n && n < window->title.size() && (window->title[n] & 0xc0) == 0x80) --n;
            std::memcpy(reinterpret_cast<char*>(l), window->title.data(), n);
            reinterpret_cast<char*>(l)[n] = 0;
            return n;
        }
        break;
    }
    return 0;
}

static BOOL CALLBACK invalidate_child(HWND child, LPARAM)
{
    if (IsWindowVisible(child)) InvalidateRect(child, nullptr, FALSE);
    return TRUE;
}

BOOL WINAPI ShowWindow(HWND h, int cmd)
{
    auto w = find(h);
    if (!w) return FALSE;
    const bool old = w->visible;
    w->visible = cmd != SW_HIDE;
    if (w->visible) w->style |= WS_VISIBLE;
    else w->style &= ~WS_VISIBLE;
    if (h == desktop().top && !desktop().offscreen) {
        if (w->visible) center_if_no_pointer();
        if (!w->visible) SDL_HideWindow(desktop().sdl);
        else if (cmd == SW_MINIMIZE || cmd == SW_SHOWMINIMIZED) SDL_MinimizeWindow(desktop().sdl);
        else if (cmd == SW_RESTORE) SDL_RestoreWindow(desktop().sdl);
        else SDL_ShowWindow(desktop().sdl);
    }
    if (w->visible != old) {
        if (w->native()) desktop().refresh = true;
        if (!w->visible && within(h, GetCapture())) ReleaseCapture();
        if (!w->visible) ValidateRect(h, nullptr);
        SendMessageA(h, WM_SHOWWINDOW, w->visible, 0);
    }
    if (w->visible && IsWindowVisible(h)) {
        InvalidateRect(h, nullptr, FALSE);
        if (!old) EnumChildWindows(h, invalidate_child, 0);
    }
    return old;
}

BOOL WINAPI CloseWindow(HWND h)
{
    if (!find(h)) return FALSE;
    ShowWindow(h, SW_MINIMIZE);
    return TRUE;
}

BOOL WINAPI IsWindow(HWND h) { return find(h) != nullptr; }
BOOL WINAPI IsWindowVisible(HWND h)
{
    while (auto w = find(h)) {
        if (!w->visible) return FALSE;
        if (!(w->style & WS_CHILD) || !w->parent) return TRUE;
        h = w->parent;
    }
    return FALSE;
}
BOOL WINAPI IsWindowEnabled(HWND h) { auto w = find(h); return w && w->enabled; }
BOOL WINAPI EnableWindow(HWND h, BOOL enabled)
{
    auto w = find(h);
    if (!w) return FALSE;
    bool old = w->enabled;
    if (old != bool(enabled)) {
        w->enabled = enabled;
        if (enabled) w->style &= ~WS_DISABLED;
        else {
            w->style |= WS_DISABLED;
            if (within(h, GetCapture())) ReleaseCapture();
            if (within(h, GetFocus())) SetFocus(w->parent);
        }
        SendMessageA(h, WM_ENABLE, bool(enabled), 0);
        changed(*w);
    }
    return !old;
}

HWND WINAPI GetActiveWindow() { return desktop().active; }
HWND WINAPI GetForegroundWindow() { return desktop().active; }
HWND WINAPI GetFocus() { return desktop().focus; }
HWND WINAPI SetActiveWindow(HWND h)
{
    auto& d = desktop();
    if (d.suspended) { d.resume_active = h; return nullptr; }
    return d.active.exchange(h);
}
HWND WINAPI SetFocus(HWND h)
{
    if (h && !IsWindowEnabled(h)) return nullptr;
    if (h && desktop().suspended) { desktop().resume_focus = h; return nullptr; }
    auto old = desktop().focus.exchange(h);
    if (old != h) {
        if (old) SendMessageA(old, WM_KILLFOCUS, WPARAM(h), 0);
        if (old == desktop().top || h == desktop().top) update_game_text();
        if (h && GetFocus() == h) SendMessageA(h, WM_SETFOCUS, WPARAM(old), 0);
        if ((find(h) && find(h)->native()) || (find(old) && find(old)->native())) desktop().refresh = true;
    }
    return old;
}

BOOL WINAPI SetForegroundWindow(HWND h)
{
    if (!find(h)) return FALSE;
    raise_window(h, HWND_TOP);
    SetActiveWindow(h);
    if (!within(h, GetFocus())) SetFocus(h);
    if (desktop().offscreen || desktop().suspended) return TRUE;
    return desktop().sdl && SDL_RaiseWindow(desktop().sdl);
}
BOOL WINAPI BringWindowToTop(HWND h) { return SetForegroundWindow(h); }

int WINAPI GetSystemMetrics(int index)
{
    switch (index) {
    case SM_CXSCREEN: case SM_CXFULLSCREEN: return desktop().width;
    case SM_CYSCREEN: case SM_CYFULLSCREEN: return desktop().height;
    case SM_CXCURSOR: case SM_CYCURSOR: case SM_CXICON: case SM_CYICON: return 32;
    case SM_CXDRAG: case SM_CYDRAG: return 4;
    case SM_CMOUSEBUTTONS: return 3;
    case SM_MOUSEPRESENT: return 1;
    default: return 0;
    }
}

BOOL WINAPI SetRect(RECT* r, int left, int top, int right, int bottom)
{
    if (!r) return FALSE;
    *r = {left, top, right, bottom};
    return TRUE;
}

BOOL WINAPI IntersectRect(RECT* out, const RECT* a, const RECT* b)
{
    if (!out || !a || !b) return FALSE;
    *out = {std::max(a->left, b->left), std::max(a->top, b->top),
            std::min(a->right, b->right), std::min(a->bottom, b->bottom)};
    if (out->left < out->right && out->top < out->bottom) return TRUE;
    *out = {};
    return FALSE;
}

BOOL WINAPI GetClientRect(HWND h, RECT* r)
{
    auto w = find(h);
    if (!w || !r) return FALSE;
    if (h == desktop().top) return SetRect(r, 0, 0, desktop().width, desktop().height);
    return SetRect(r, 0, 0, w->width(), w->combo() ? w->field_height : w->height());
}

BOOL WINAPI ClientToScreen(HWND h, POINT* pt)
{
    if (!pt || !find(h)) return FALSE;
    while (auto w = find(h)) {
        pt->x += w->rect.left;
        pt->y += w->rect.top;
        h = w->parent;
    }
    return TRUE;
}

BOOL WINAPI ScreenToClient(HWND h, POINT* pt)
{
    POINT origin{};
    if (!pt || !ClientToScreen(h, &origin)) return FALSE;
    pt->x -= origin.x;
    pt->y -= origin.y;
    return TRUE;
}

BOOL WINAPI GetWindowRect(HWND h, RECT* r)
{
    POINT origin{};
    if (!GetClientRect(h, r) || !ClientToScreen(h, &origin)) return FALSE;
    r->left = origin.x;
    r->top = origin.y;
    r->right += origin.x;
    r->bottom += origin.y;
    return TRUE;
}

BOOL WINAPI AdjustWindowRect(RECT* r, DWORD, BOOL) { return r != nullptr; }
BOOL WINAPI AdjustWindowRectEx(RECT* r, DWORD, BOOL, DWORD) { return r != nullptr; }

BOOL WINAPI SetWindowPos(HWND h, HWND after, int x, int y, int width, int height, UINT flags)
{
    auto w = find(h);
    if (!w) return FALSE;
    WINDOWPOS pos{h, after, x, y, width, height, flags};
    if (!(flags & SWP_NOSENDCHANGING)) {
        SendMessageA(h, WM_WINDOWPOSCHANGING, 0, LPARAM(&pos));
        if (!find(h)) return FALSE;
        x = pos.x; y = pos.y; width = pos.cx; height = pos.cy;
        flags = pos.flags;
    }
    if (!(flags & SWP_NOZORDER)) raise_window(h, pos.hwndInsertAfter);
    if (flags & SWP_NOMOVE) { x = w->rect.left; y = w->rect.top; }
    if (flags & SWP_NOSIZE) {
        width = w->rect.right - w->rect.left;
        height = w->rect.bottom - w->rect.top;
    }
    // The engine repositions controls using their folded GetWindowRect.
    // A combo's dropdown still needs the full height from its template.
    const int full_height = w->combo() && height == w->field_height ? std::max(height, w->height()) : height;
    w->rect = {x, y, x+width, y+full_height};
    if (h == desktop().top && !(flags & SWP_NOSIZE) && width > 0 && height > 0) {
        auto& d = desktop();
        const auto state = SDL_GetWindowFlags(d.sdl);
        const bool windowed = !(state & (SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MAXIMIZED));
        const bool changed = width != d.width || height != d.height;
        const bool center = battle_input && changed && !(state & SDL_WINDOW_HIDDEN);
        // The engine changes the logical display through MoveWindow or
        // SetWindowPos. A user resizing the SDL window only changes scaling.
        if (changed) {
            if (!set_resolution(d, width, height) ||
                !ra2_ddraw_set_output(width, height, present, fullscreen, nullptr)) return FALSE;
            if (d.texture) SDL_DestroyTexture(d.texture);
            d.texture = nullptr;
            d.width = width;
            d.height = height;
        }
        if (windowed && (changed || !battle_input)) {
            int ww = width, wh = height;
            SDL_Rect available{};
            if (center && SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(d.sdl), &available)) {
                int t = 0, l = 0, b = 0, r = 0;
                SDL_GetWindowBordersSize(d.sdl, &t, &l, &b, &r);
                const int maxw = available.w - l - r, maxh = available.h - t - b;
                // Only shrink the physical window. Keep the selected map resolution.
                if (maxw > 0 && maxh > 0 && (ww > maxw || wh > maxh)) {
                    const double factor = std::min(double(maxw) / ww, double(maxh) / wh);
                    ww = std::max(1, int(width * factor + .5));
                    wh = std::max(1, int(height * factor + .5));
                }
            }
            // Wayland can place a new toplevel but cannot move a mapped
            // one. Ask again when switching between the shell and a battle.
            const bool remap = center && !std::strcmp(driver(), "wayland");
            if (remap) SDL_HideWindow(d.sdl);
            SDL_SetWindowSize(d.sdl, ww, wh);
            if (remap) SDL_ShowWindow(d.sdl);
            if (center && !std::strcmp(driver(), "x11"))
                SDL_SetWindowPosition(d.sdl, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
        }
        update_mouse_grab(true);
    }
    if (h == desktop().top) center_if_no_pointer();
    if (flags & SWP_SHOWWINDOW) ShowWindow(h, SW_SHOW);
    if (flags & SWP_HIDEWINDOW) ShowWindow(h, SW_HIDE);
    SendMessageA(h, WM_WINDOWPOSCHANGED, 0, LPARAM(&pos));
    if (!(flags & SWP_NOMOVE)) SendMessageA(h, WM_MOVE, 0, MAKELPARAM(x, y));
    if (!(flags & SWP_NOSIZE)) SendMessageA(h, WM_SIZE, SIZE_RESTORED, MAKELPARAM(width, height));
    if (!(flags & SWP_NOREDRAW)) InvalidateRect(h, nullptr, FALSE);
    return TRUE;
}

BOOL WINAPI MoveWindow(HWND h, int x, int y, int w, int height, BOOL repaint)
{
    return SetWindowPos(h, nullptr, x, y, w, height, SWP_NOZORDER | (repaint ? 0 : SWP_NOREDRAW));
}

BOOL WINAPI InvalidateRect(HWND h, const RECT* rect, BOOL erase)
{
    auto w = find(h ? h : desktop().top.load());
    if (!w) return FALSE;
    if (!w->redraw || !IsWindowVisible(w->handle)) return TRUE;
    RECT area{};
    if (!GetClientRect(w->handle, &area) || (rect && !IntersectRect(&area, &area, rect))) return TRUE;
    if (w->dirty) {
        area.left = std::min(w->invalid.left, area.left);
        area.top = std::min(w->invalid.top, area.top);
        area.right = std::max(w->invalid.right, area.right);
        area.bottom = std::max(w->invalid.bottom, area.bottom);
    }
    w->invalid = area;
    w->erase |= erase != 0;
    if (w->native()) desktop().refresh = true;
    if (!w->dirty) queue(w->handle, WM_PAINT, 0, 0);
    w->dirty = true;
    return TRUE;
}

BOOL WINAPI ValidateRect(HWND h, const RECT* rect)
{
    auto w = find(h);
    if (!w) return FALSE;
    if (rect && (w->invalid.left < rect->left || w->invalid.right > rect->right ||
                 w->invalid.top < rect->top || w->invalid.bottom > rect->bottom)) return TRUE;
    w->dirty = false;
    w->erase = false;
    w->invalid = {};
    return TRUE;
}

BOOL WINAPI GetUpdateRect(HWND h, RECT* rect, BOOL)
{
    auto w = find(h);
    if (rect) *rect = w ? w->invalid : RECT{};
    return w && w->dirty;
}

BOOL WINAPI UpdateWindow(HWND h)
{
    if (h && desktop().locked == h) return TRUE;
    auto w = find(h);
    if (!w) return FALSE;
    if (w->dirty && IsWindowVisible(h)) SendMessageA(h, WM_PAINT, 0, 0);
    if (w->native()) refresh_controls();
    return TRUE;
}
