// SPDX-License-Identifier: GPL-3.0-or-later
#include "wayland_shm.h"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstring>
#include <dlfcn.h>
#include <sys/mman.h>
#include <unistd.h>

// SDL uses EGL even for SDL_RENDER_DRIVER=software on Wayland. On machines
// without accelerated GL the last copy can therefore involve a 3D renderer.
// Use the compositor's shared-memory protocol directly when it is available.
// Load the same client as SDL, so X11-only installs still work without it.
struct wl_proxy;
struct wl_interface;
struct wl_display;
struct wl_registry;
struct wl_buffer;

namespace ra2::window::wayland {
namespace {
using Proxy = wl_proxy;
using Interface = const wl_interface*;
using Hook = void (*)();

// Core protocol v1 request numbers from wayland.xml. Library-owned
// interface descriptors provide the signatures and wire types.
enum Request : uint32_t {
    display_registry = 1, registry_bind = 0, shm_create_pool = 0,
    pool_buffer = 0, pool_destroy = 1, buffer_destroy = 0,
    surface_attach = 1, surface_damage = 2, surface_commit = 6
};
constexpr uint32_t destroy = 1, xrgb8888 = 1;
// Bound an individual 32-bit buffer to 64 MiB on the i386 target.
bool valid_size(int width, int height)
{
    return width > 0 && height > 0 && int64_t(width) * height <= 16 * 1024 * 1024;
}

struct Client {
    void* library;
    Proxy* (*send)(Proxy*, uint32_t, Interface, uint32_t, uint32_t, ...);
    uint32_t (*version)(Proxy*);
    int (*listen)(Proxy*, Hook*, void*);
    void (*discard)(Proxy*);
    int (*roundtrip)(wl_display*);
    int (*flush)(wl_display*);
    Interface registry, shm, pool, buffer;

    template<class T>
    bool load(T& out, const char* name)
    {
        out = reinterpret_cast<T>(dlsym(library, name));
        return out != nullptr;
    }
    bool resolve()
    {
        library = dlopen("libwayland-client.so.0", RTLD_NOW | RTLD_NOLOAD);
        return library && load(send, "wl_proxy_marshal_flags") && load(version, "wl_proxy_get_version") &&
               load(listen, "wl_proxy_add_listener") && load(discard, "wl_proxy_destroy") &&
               load(roundtrip, "wl_display_roundtrip") && load(flush, "wl_display_flush") &&
               load(registry, "wl_registry_interface") && load(shm, "wl_shm_interface") &&
               load(pool, "wl_shm_pool_interface") && load(buffer, "wl_buffer_interface");
    }
};

struct Slot {
    Proxy* buffer = nullptr;
    SDL_Surface* output = nullptr;
    void* memory = MAP_FAILED;
    size_t bytes = 0;
    bool busy = false;

    static void released(void* ctx, wl_buffer*)
    {
        static_cast<Slot*>(ctx)->busy = false;
    }

    void clear(Client& client)
    {
        if (buffer) client.send(buffer, buffer_destroy, nullptr, 1, destroy);
        if (output) SDL_DestroySurface(output);
        if (memory != MAP_FAILED) munmap(memory, bytes);
        *this = {};
    }

    bool prepare(Client& client, Proxy* shared, int width, int height)
    {
        if (buffer && output && output->w == width && output->h == height) return true;
        clear(client);
        const int stride = width * 4;
        bytes = size_t(stride) * height;
        const int fd = memfd_create("ra2-frame", MFD_CLOEXEC);
        if (fd < 0) return false;
        Proxy* pool = nullptr;
        if (ftruncate(fd, bytes) == 0) {
            memory = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
            if (memory != MAP_FAILED)
                pool = client.send(shared, shm_create_pool, client.pool, 1, 0, nullptr, fd, int(bytes));
        }
        ::close(fd);
        if (!pool) return false;
        buffer = client.send(pool, pool_buffer, client.buffer, 1, 0,
                             nullptr, 0, width, height, stride, xrgb8888);
        client.send(pool, pool_destroy, nullptr, 1, destroy);
        static Hook events[]{reinterpret_cast<Hook>(released)};
        if (!buffer || client.listen(buffer, events, this)) return false;
        output = SDL_CreateSurfaceFrom(width, height, SDL_PIXELFORMAT_XRGB8888, memory, stride);
        return output;
    }
};

struct Size {
    int width, height;
    SDL_Rect rect;
    bool read(SDL_Window* current, const SDL_Surface* canvas)
    {
        if (!SDL_GetWindowSizeInPixels(current, &width, &height) || !valid_size(width, height)) return false;
        const double scale = std::min(double(width) / canvas->w, double(height) / canvas->h);
        rect.w = std::max(1, int(canvas->w * scale + .5));
        rect.h = std::max(1, int(canvas->h * scale + .5));
        rect.x = (width - rect.w) / 2;
        rect.y = (height - rect.h) / 2;
        return true;
    }
};
} // namespace

struct Screen::State {
    Client client{};
    wl_display* display = nullptr;
    Proxy* shared = nullptr;
    SDL_Window* window = nullptr;
    SDL_Surface* canvas = nullptr;
    SDL_Renderer* renderer = nullptr;
    // Never write to a buffer before the compositor's release event.
    Slot slots[3];

    ~State()
    {
        if (renderer) SDL_DestroyRenderer(renderer);
        if (canvas) SDL_DestroySurface(canvas);
        for (auto& slot : slots) slot.clear(client);
        if (shared) client.discard(shared);
        if (client.library) dlclose(client.library);
    }

    static void advertised(void* data, wl_registry* registry, uint32_t name, const char* type, uint32_t)
    {
        auto& s = *static_cast<State*>(data);
        if (!s.shared && !std::strcmp(type, "wl_shm")) {
            s.shared = s.client.send(reinterpret_cast<Proxy*>(registry), registry_bind, s.client.shm, 1, 0,
                                     name, "wl_shm", 1u, nullptr);
        }
    }

    static void removed(void*, wl_registry*, uint32_t) {}

    bool connect(SDL_Window* w)
    {
        window = w;
        auto props = SDL_GetWindowProperties(window);
        display = static_cast<wl_display*>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr));
        if (!display || !client.resolve()) return false;
        auto* parent = reinterpret_cast<Proxy*>(display);
        auto* registry = client.send(parent, display_registry, client.registry, client.version(parent), 0, nullptr);
        if (!registry) return false;
        static Hook events[]{reinterpret_cast<Hook>(advertised), reinterpret_cast<Hook>(removed)};
        const bool ok = client.listen(registry, events, this) == 0 && client.roundtrip(display) >= 0;
        client.discard(registry);
        return ok && shared;
    }
};

Screen::Screen() = default;
Screen::~Screen() = default;

SDL_Renderer* Screen::open(SDL_Window* window, int width, int height)
{
    state = std::make_unique<State>();
    Size size;
    if (state->connect(window) && resize(width, height) && size.read(window, state->canvas) &&
        state->slots[0].prepare(state->client, state->shared, size.width, size.height))
        return state->renderer;
    close();
    return nullptr;
}

SDL_Renderer* Screen::resize(int width, int height)
{
    // Only a change in the game's logical resolution needs a new canvas.
    // Ordinary window resizes use the same canvas and change the blit area.
    if (!state || !valid_size(width, height)) return nullptr;
    auto* next = SDL_CreateSurface(width, height, SDL_PIXELFORMAT_XRGB8888);
    if (!next) return nullptr;
    auto* renderer = SDL_CreateSoftwareRenderer(next);
    if (!renderer) {
        SDL_DestroySurface(next);
        return nullptr;
    }
    if (state->renderer) SDL_DestroyRenderer(state->renderer);
    if (state->canvas) SDL_DestroySurface(state->canvas);
    state->renderer = renderer;
    state->canvas = next;
    return renderer;
}

void Screen::close()
{
    state.reset();
}

bool Screen::show(bool& pending)
{
    if (!state) return false;
    auto* current = state->window;
    auto* canvas = state->canvas;
    auto& client = state->client;
    if (SDL_GetWindowFlags(current) & (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED)) return true;
    auto props = SDL_GetWindowProperties(current);
    auto* surface = static_cast<Proxy*>(SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr));
    Size s;
    if (!surface || !s.read(current, canvas)) return false;
    for (auto& slot : state->slots) {
        if (slot.busy) continue;
        if (!slot.prepare(client, state->shared, s.width, s.height)) return false;
        if ((s.rect.w != s.width || s.rect.h != s.height) && !SDL_FillSurfaceRect(slot.output, nullptr, 0))
            return false;
        const auto mode = s.rect.w < canvas->w || s.rect.h < canvas->h ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST;
        if (!SDL_BlitSurfaceScaled(canvas, nullptr, slot.output, &s.rect, mode)) return false;
        const uint32_t v = client.version(surface);
        client.send(surface, surface_attach, nullptr, v, 0, slot.buffer, 0, 0);
        client.send(surface, surface_damage, nullptr, v, 0, 0, 0, INT_MAX, INT_MAX);
        client.send(surface, surface_commit, nullptr, v, 0);
        slot.busy = true;
        return client.flush(state->display) >= 0 || errno == EAGAIN;
    }
    // Retry the newest frame after the next SDL event pump.
    pending = true;
    return true;
}

bool Screen::from_window(float x, float y, float* px, float* py) const
{
    if (!state) return false;
    auto* current = state->window;
    auto* canvas = state->canvas;
    Size s;
    int w, h;
    if (!s.read(current, canvas) || !SDL_GetWindowSize(current, &w, &h) || w <= 0 || h <= 0) return false;
    *px = (x * s.width / w - s.rect.x) * canvas->w / s.rect.w;
    *py = (y * s.height / h - s.rect.y) * canvas->h / s.rect.h;
    return true;
}

bool Screen::to_window(float x, float y, float* px, float* py) const
{
    if (!state) return false;
    auto* current = state->window;
    auto* canvas = state->canvas;
    Size s;
    int w, h;
    if (!s.read(current, canvas) || !SDL_GetWindowSize(current, &w, &h) || w <= 0 || h <= 0) return false;
    *px = (s.rect.x + x * s.rect.w / canvas->w) * w / s.width;
    *py = (s.rect.y + y * s.rect.h / canvas->h) * h / s.height;
    return true;
}
} // namespace ra2::window::wayland
