// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <memory>
#include <filesystem>
#include <optional>
#include "file_path.h"
#include "movie_captions.h"
#include "always.h"
#include "cd.h"
#include "keyboard.h"
#include "movies.h"
#include "vector.h"
#include "vqa.h"
#include "bsurface.h"
#include <strings.h>
#include "winstub.h"
#include "_surface.h"
#include "dsurface.h"
#include "bink.h"
#include "ra2_ddraw.h"
#include "window.h"
#include "../font/scoped_text.h"
#include "../font/trial_font.h"
#include "ccfile.h"
#include "game_archive.h"

extern KeyboardClass* Keyboard;
extern unsigned char CurrentPalette[768];
extern int audioInitialized;
extern int AudioDeviceAvailable();
extern int __fastcall Audio_Init(int);
extern int AudioSetUp();
extern int Audio_Open_Device();
extern void Audio_Shutdown();
extern void Set_Palette(void const*);

namespace {
// Do not change the menu's font or data directory for an external clip.
struct MovieText {
    using Alias = std::optional<ra2::files::FileAlias>;
    ra2::movie::CaptionFiles previous = ra2::movie::selected_captions;
    Alias md, classic;
    BitFont* original = BitFont::Instance;
    std::optional<BitFont> fallback;

    explicit MovieText(const std::filesystem::path& directory)
    {
        if (!directory.empty()) {
            auto find = [&](Alias& alias, const char* name) {
                try {
                    alias.emplace((directory / name).c_str());
                } catch (const std::system_error&) {
                    // Missing or unreadable optional files are skipped.
                }
            };
            find(md, "subtitlemd.txt");
            find(classic, "subtitle.txt");
        }
        if ((!original || !original->InternalPTR) &&
            (md || classic || CCFileClass("subtitlemd.txt").Is_Available() ||
             CCFileClass("subtitle.txt").Is_Available())) {
            fallback.emplace(nullptr);
            if (ra2::trial::install_font(*fallback)) BitFont::Instance = &*fallback;
        }
        ra2::movie::selected_captions = {md ? md->name() : nullptr, classic ? classic->name() : nullptr};
    }

    ~MovieText()
    {
        ra2::movie::selected_captions = previous;
        BitFont::Instance = original;
    }
};

void report_captions(const MovieSubtitles* captions)
{
    if (captions && captions->mSubTitles && captions->SubSurface)
        std::printf("ra2: %d movie captions\n", captions->mSubTitles->Count());
}

struct Display {
    DiskID previous = CD::Get_Required_Disk();
    bool previous_sound = ra2::movie::enable_sound(true);
    Display() { CD::Set_Required_Disk(DISK_LOCAL); }
    ~Display()
    {
        VisibleSurface = nullptr;
        PaletteSurface = nullptr;
        Reset_Video_Mode();
        ra2::movie::enable_sound(previous_sound);
        CD::Set_Required_Disk(previous);
    }
};

// The standalone viewer only needs the engine's DirectSound device.
// It can play movie audio without loading the game's sound libraries.
struct VqaAudio {
    const bool own = !audioInitialized && !AudioDeviceAvailable();
    VqaAudio()
    {
        if (own) {
            Audio_Init(0);
            AudioSetUp();
            Audio_Open_Device();
        }
    }
    ~VqaAudio() { if (own) Audio_Shutdown(); }
};

struct PaletteRestore {
    unsigned char saved[768];
    PaletteRestore() { std::memcpy(saved, CurrentPalette, sizeof(saved)); }
    ~PaletteRestore() { Set_Palette(saved); }
};

int play_vqa(const char* name, bool test, DSurface& screen)
{
    PaletteRestore palette;
    VqaAudio sound;
    const Rect empty(0,0,0,0);
    VQHandle* player = Movie_Create(name, &screen, empty, empty, 255, false);
    if (!player) {
        std::fprintf(stderr, "ra2: %s: could not open VQA movie\n", name);
        return 1;
    }
    VQMovieHandle movie(player);
    report_captions(player->Subtitles);
    const int w = movie.Width, h = movie.Height, count = player->VQA->Frame_Count();
    const int mode = player->VQA->Get_Desired_Color_Mode();
    std::printf("ra2: VQMovieHandle %dx%d, %d frames, VQA version %d\n", w, h, count,
                player->VQA->Get_VQA_Version());
    if (w <= 0 || h <= 0 || !player->InitialRect.Is_Valid() ||
        (mode != 0 && mode != 1 && mode != 4)) {
        std::fprintf(stderr, "ra2: unsupported VQA size or colour mode\n");
        return 1;
    }
    // The engine expands palette frames into RGB565 for every display path.
    // Large movies retain their full-size delta frame in VQHandle and
    // supply just the fitted picture here. Captions stay at screen scale.
    BSurface frame(player->InitialRect.Width, player->InitialRect.Height, 2);
    BSurface canvas(screen.Get_Width(), screen.Get_Height(), 2);
    frame.Fill(0);
    canvas.Fill(0);
    player->DrawSurface = &frame;
    const auto area = player->StretchRect;
    if (area.Width != frame.Get_Width() || area.Height != frame.Get_Height()) return 1;
    if (w != area.Width || h != area.Height)
        std::printf("ra2: picture %dx%d at %d,%d\n", area.Width, area.Height, area.X, area.Y);
    if (!player->VQA->Set_Draw_Buffer(nullptr, w, h)) return 1;

    const auto before = ra2::window::presentations();
    bool paused = false, suspended = false;
    while (MainWindow && !movie.FramesLeft()) {
        if (Keyboard->Check()) {
            const auto key = Keyboard->Get();
            if ((key & 255) == VK_ESCAPE) return 0;
            if (key == VK_SPACE) paused = !paused;
        }
        if (!MainWindow) return 0;
        if (test) GameInFocus = true;
        if (suspended != (paused || !GameInFocus)) {
            suspended = !suspended;
            movie.Pause(suspended);
        }
        if (suspended || !movie.AdvanceFrame()) {
            Sleep(suspended ? 12 : 2);
            continue;
        }
        auto* subtitles = player->Subtitles ? player->Subtitles->SubSurface : nullptr;
        if (subtitles) canvas.Fill(0);
        if (!canvas.Blit_From(area, frame, frame.Get_Rect())) return 1;
        if (subtitles) {
            auto from = subtitles->Get_Rect();
            Rect to((canvas.Get_Width() - from.Width)/2, canvas.Get_Height() - from.Height, from.Width, from.Height);
            canvas.Blit_From(to, *subtitles, from, true);
        }
        if (!screen.Blit_From(canvas)) return 1;
        if (test) break;
    }
    if (!test && MainWindow && player->VQA->Current_Frame() != count) {
        std::fprintf(stderr, "ra2: %s: incomplete VQA movie\n", name);
        return 1;
    }
    return ra2::window::presentations() > before ? 0 : 1;
}
} // namespace

int play_movie(const char* name, bool test)
try {
    // Give the decoder a short read-only alias, even for a long external path.
    std::filesystem::path directory;
    std::optional<ra2::files::FileAlias> selected;
    if (name && std::filesystem::path(name).has_parent_path()) {
        const auto path = std::filesystem::absolute(name).lexically_normal();
        directory = path.parent_path();
        selected.emplace(path.c_str());
        name = selected->name();
    }
    if (!name || !*name || std::strlen(name) >= 240) {
        std::fprintf(stderr, "ra2: invalid movie name\n");
        return 1;
    }
    Display display;
    ra2::game::Packages packages;
    packages.mount_core();
    packages.mount_movies();
    Prep_Direct_Draw();
    if (!DirectDrawObject || !Set_Video_Mode(MainWindow, 800, 600, 16)) return 1;
    std::unique_ptr<DSurface> screen(DSurface::Create_Primary());
    if (!screen || screen->Bytes_Per_Pixel() != 2) return 1;
    VisibleSurface = screen.get();
    ra2::game::ScopedText text;
    MovieText captions(directory);
    const char* ext = std::strrchr(name, '.');
    if (ext && !strcasecmp(ext, ".vqa")) return play_vqa(name, test, *screen);
    BinkHandle movie(name);
    if (!movie.Bink) {
        std::fprintf(stderr, "ra2: %s: %s\n", name, *BinkGetError() ? BinkGetError() : "movie not found");
        return 1;
    }
    report_captions(movie.Subtitles);
    auto& info = *movie.Bink;
    std::printf("ra2: BinkHandle %dx%d, %u frames at %u/%u fps\n", info.Width, info.Height,
                info.Frames, info.FrameRate, info.FrameRateDiv);
    const auto& area = movie.DestRect;
    if (info.Width != area.Width || info.Height != area.Height)
        std::printf("ra2: picture %dx%d at %d,%d\n", area.Width, area.Height, area.X, area.Y);
    const unsigned before = ra2::window::presentations();
    bool paused = false;
    while (MainWindow && !movie.Is_Finished()) {
        if (Keyboard->Check()) {
            const auto key = Keyboard->Get();
            if ((key & 255) == VK_ESCAPE) return 0;
            if (key == VK_SPACE) { paused = !paused; movie.Pause(paused); }
        }
        if (test) GameInFocus = true;
        if (!MainWindow) return 0;
        if (paused || !movie.Render_Frame()) Sleep(paused || !GameInFocus ? 33 : 2);
        else if (test) break;
    }
    if (BinkGetError()[0]) {
        std::fprintf(stderr, "ra2: %s\n", BinkGetError());
        return 1;
    }
    return ra2::window::presentations() > before ? 0 : 1;
} catch (const std::exception& e) {
    std::fprintf(stderr, "ra2: movie: %s\n", e.what());
    return 1;
}
