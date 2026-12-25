// SPDX-License-Identifier: GPL-3.0-or-later
#include "frame_upload.h"
#ifdef __APPLE__
#include "metal_batch.h"
#endif
#include <SDL3/SDL_opengl.h>
#include <cstring>

namespace ra2::window {
namespace {
bool desktop_gl(SDL_Renderer* renderer)
{
    const char* name = SDL_GetRendererName(renderer);
    return name && !std::strcmp(name, "opengl") && SDL_GL_GetCurrentContext();
}

template<typename T> T proc(const char* name)
{
    return reinterpret_cast<T>(SDL_GL_GetProcAddress(name));
}

// The SDL OpenGL renderer emulates RGB565 by converting the frame on
// the CPU. Desktop GL accepts packed 565 directly. Keep SDL in charge
// of the texture, shader, scaling, window and overlays.
bool upload_gl(SDL_Renderer* renderer, SDL_Texture* texture, const Uint8* pixels,
               int pitch, const Ra2Region* regions, int count)
{
    if (!desktop_gl(renderer) || !SDL_FlushRenderer(renderer)) return false;
    const auto props = SDL_GetTextureProperties(texture);
    const auto id = SDL_GetNumberProperty(props, SDL_PROP_TEXTURE_OPENGL_TEXTURE_NUMBER, 0);
    if (!id || SDL_GetNumberProperty(props, SDL_PROP_TEXTURE_OPENGL_TEXTURE_TARGET_NUMBER, 0) != GL_TEXTURE_2D)
        return false;
    auto bind = proc<decltype(&glBindTexture)>("glBindTexture");
    auto read = proc<decltype(&glGetIntegerv)>("glGetIntegerv");
    auto store = proc<decltype(&glPixelStorei)>("glPixelStorei");
    auto update = proc<decltype(&glTexSubImage2D)>("glTexSubImage2D");
    auto error = proc<decltype(&glGetError)>("glGetError");
    if (!bind || !read || !store || !update || !error || error() != GL_NO_ERROR) return false;

    GLint binding = 0, alignment = 4, row = 0;
    read(GL_TEXTURE_BINDING_2D, &binding);
    read(GL_UNPACK_ALIGNMENT, &alignment);
    read(GL_UNPACK_ROW_LENGTH, &row);
    bind(GL_TEXTURE_2D, GLuint(id));
    store(GL_UNPACK_ALIGNMENT, 2);
    store(GL_UNPACK_ROW_LENGTH, pitch / 2);
    for (int i = 0; i < count; ++i) {
        const auto& r = regions[i];
        update(GL_TEXTURE_2D, 0, r.x, r.y, r.w, r.h, GL_RGB, GL_UNSIGNED_SHORT_5_6_5,
               pixels + r.y * pitch + r.x * 2);
    }
    store(GL_UNPACK_ROW_LENGTH, row);
    store(GL_UNPACK_ALIGNMENT, alignment);
    bind(GL_TEXTURE_2D, binding);
    return error() == GL_NO_ERROR;
}
}

const char* gl_device(SDL_Renderer* renderer)
{
    if (!desktop_gl(renderer)) return nullptr;
    auto name = proc<decltype(&glGetString)>("glGetString");
    return name ? reinterpret_cast<const char*>(name(GL_RENDERER)) : nullptr;
}

bool upload_frame(SDL_Renderer* renderer, SDL_Texture*& texture, int width, int height,
                  const void* pixels, int pitch, const Ra2Region* regions, int count)
{
    const Ra2Region full{0, 0, width, height};
    if (!texture || !regions) {
        regions = &full;
        count = 1;
    }
    if (!count) return true;
#ifdef __APPLE__
    if (ra2::gpu::active()) {
        if (!texture)
            texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, width, height);
        if (!texture) return false;
        void* native = SDL_GetPointerProperty(SDL_GetTextureProperties(texture), "ra2.metal.texture", nullptr);
        if (ra2::gpu::present(native, pixels, width, height, pitch)) return true;
        // Non-shared inputs (e.g. a standalone test or a third party SDL).
        ra2::gpu::sync();
    }
#endif
    const auto* data = static_cast<const Uint8*>(pixels);
    if (!texture && desktop_gl(renderer))
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STATIC, width, height);
    if (texture && texture->format == SDL_PIXELFORMAT_XRGB8888) {
        if (upload_gl(renderer, texture, data, pitch, regions, count)) return true;
        SDL_DestroyTexture(texture);
        texture = nullptr;
    }
    if (!texture) {
        texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, width, height);
        return texture && SDL_UpdateTexture(texture, nullptr, pixels, pitch);
    }
    for (int i = 0; i < count; ++i) {
        const auto& r = regions[i];
        SDL_Rect area{r.x, r.y, r.w, r.h};
        if (!SDL_UpdateTexture(texture, &area, data + r.y * pitch + r.x * 2, pitch)) return false;
    }
    return true;
}
}
