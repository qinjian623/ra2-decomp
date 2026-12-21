// SPDX-License-Identifier: GPL-3.0-or-later
#include "assets.h"
#include <SDL3/SDL.h>
#include <charconv>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>

static void check(bool ok)
{
    if (!ok)
        throw std::runtime_error(SDL_GetError());
}

int main(int argc, char **argv)
try {
    ++argv;
    --argc;
    const bool test = argc && std::string_view(*argv) == "--test";
    if (test) {
        ++argv;
        --argc;
    }
    const bool map = argc && std::string_view(*argv) == "--map";
    if ((map && argc != 2) || (!map && argc != 0 && argc != 2 && argc != 3)) {
        std::cerr << "Usage: ra2-preview [--test] [--map file.yrm | file.shp file.pal [frame]]\n"
                     "An asset can also be given as archive.mix:entry\n";
        return 2;
    }
    unsigned index = 0;
    if (argc == 3) {
        std::string_view arg(argv[2]);
        auto end = arg.data() + arg.size();
        auto parsed = std::from_chars(arg.data(), end, index);
        if (parsed.ec != std::errc{} || parsed.ptr != end)
            throw std::invalid_argument("Invalid frame number");
    }
    ra2::Bytes shape, palette;
    ra2::Frame frame;
    if (!argc) {
        frame = ra2::pattern(1);
    } else if (map) {
        frame = ra2::map_frame(ra2::read_asset(argv[1]));
    } else {
        shape = ra2::read_asset(argv[0]);
        palette = ra2::read_asset(argv[1]);
        frame = ra2::read_frame(shape, palette, index);
    }

    check(SDL_Init(SDL_INIT_VIDEO));
    struct Quit {
        ~Quit() { SDL_Quit(); }
    } quit;
    std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("RA2 | Asset preview", 960, 600, SDL_WINDOW_RESIZABLE),
        SDL_DestroyWindow);
    check(bool(window));
    std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
        SDL_CreateRenderer(window.get(), nullptr), SDL_DestroyRenderer);
    auto *r = renderer.get();
    check(r != nullptr);
    check(SDL_SetRenderLogicalPresentation(r, frame.width, frame.height,
                                           SDL_LOGICAL_PRESENTATION_LETTERBOX));
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> texture(
        SDL_CreateTexture(r, SDL_PIXELFORMAT_XRGB1555, SDL_TEXTUREACCESS_STATIC, frame.width,
                          frame.height),
        SDL_DestroyTexture);
    check(bool(texture));
    check(SDL_SetTextureScaleMode(texture.get(), SDL_SCALEMODE_NEAREST));
    bool test_pending = test;
    for (;;) {
        check(SDL_UpdateTexture(texture.get(), nullptr, frame.pixels.data(), 2 * frame.width));
        check(SDL_RenderClear(r));
        check(SDL_RenderTexture(r, texture.get(), nullptr, nullptr));
        check(SDL_RenderPresent(r));
        if (test_pending) {
            // Resize and expose events may be queued before the synthetic Esc.
            test_pending = false;
            std::cout << SDL_GetCurrentVideoDriver() << " " << frame.width << "x" << frame.height
                      << "\n";
            SDL_Event key{};
            key.type = SDL_EVENT_KEY_DOWN;
            key.key.key = SDLK_ESCAPE;
            check(SDL_PushEvent(&key));
        }
        SDL_Event event;
        while (true) {
            check(SDL_WaitEvent(&event));
            if (event.type == SDL_EVENT_QUIT ||
                (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE))
                return 0;
            if (event.type == SDL_EVENT_WINDOW_EXPOSED ||
                event.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED)
                break;
            if (!shape.empty() && event.type == SDL_EVENT_KEY_DOWN &&
                (event.key.key == SDLK_LEFT || event.key.key == SDLK_RIGHT)) {
                const unsigned count = shape[6] + (shape[7] << 8);
                index = (index + (event.key.key == SDLK_RIGHT ? 1 : count - 1)) % count;
                frame = ra2::read_frame(shape, palette, index);
                break;
            }
        }
    }
} catch (const std::exception &error) {
    std::cerr << error.what() << '\n';
    return 1;
}
