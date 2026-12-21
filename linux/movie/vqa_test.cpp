// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the original VQA decoder and its DirectSound stream with local
// synthetic clips. The Python driver can also capture sound using SDL's disk driver.
#include <SDL3/SDL.h>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <dsound.h>
#include "always.h"
#include "movies.h"
#include "vqa.h"
#include "vqoption.h"
#include "bsurface.h"
#include "game_directory.h"
#include "window.h"
#include "globals.h"
#include "keyboard.h"
#include "winstub.h"
#include "goptions.h"
#include "components.h"
#include "cd.h"
#include "mixfile.h"
#include "dsurface.h"
#include "_surface.h"
#include "subtitle.h"
#include "vector.h"
#include "_rect.h"
#include "_xmouse.h"
#include "wwmous.h"
#include "movie.h"
#include "../font/scoped_text.h"

void __fastcall Play_Ingame_Movie(char const*, bool);
void __fastcall Pause_Ingame_Movie(bool);
bool Has_Ingame_Movies();
void Stop_Ingame_Movie();
void __fastcall Play_Movie_Simple(char const*);

extern int MessageLoopCount;
extern KeyboardClass* Keyboard;
extern unsigned char CurrentPalette[768];
extern int __fastcall FUN_00406B10(int);
extern int AudioSetUp();
extern int Audio_Open_Device();
extern void Audio_Shutdown();
extern IDirectSound* GetDirectSoundObject();
SDL_AudioDeviceID ra2_test_audio_id(IDirectSound*);

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "VQA check %d: %s (%s)\n", __LINE__, #expr, SDL_GetError()); \
    std::abort(); } } while (false)

namespace {
LRESULT CALLBACK procedure(HWND window, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_DESTROY) MainWindow = nullptr;
    return DefWindowProcA(window, msg, wp, lp);
}

struct Samples {
    std::atomic<bool> high{false}, low{false};
};
void SDLCALL observe(void* opaque, const SDL_AudioSpec*, float* data, int bytes)
{
    auto& out = *static_cast<Samples*>(opaque);
    for (int i = 0; i < bytes / int(sizeof(float)); ++i) {
        if (data[i] > 0.01f) out.high = true;
        if (data[i] < -0.01f) out.low = true;
    }
}

VQHandle* open_clip(const char* name, BSurface& surface)
{
    const Rect empty(0,0,0,0);
    return Movie_Create(name, &surface, empty, empty, 192, false);
}

// Exercise disk, nested MIX and preloaded streams with the same operations.
// Rewinding to the first byte is a valid seek, including after a peek.
void check_stream(VQAClass& movie, long (VQAClass::*handler)(long, void*, long), char* name)
{
    auto call = [&](long action, void* data, long n) { return (movie.*handler)(action, data, n); };
    CHECK(call(VQACMD_OPEN, name, 0) == 0);
    int length = 0;
    CHECK(call(VQACMD_SIZE, &length, 0) == 0 && length > 64);
    char bytes[4]{};
    auto header = [&]() {
        CHECK(call(VQACMD_READ, bytes, sizeof(bytes)) == 0);
        CHECK(!std::memcmp(bytes, "FORM", sizeof(bytes)));
    };
    auto* current = reinterpret_cast<void*>(SEEK_CUR);
    auto* end = reinterpret_cast<void*>(SEEK_END);
    CHECK(call(VQACMD_SEEK, nullptr, 0) == 0);
    header();
    CHECK(call(VQACMD_SEEKPEEK, current, -4) == 0);
    header();
    CHECK(call(VQACMD_SEEKPEEK, nullptr, 1) == 0);
    CHECK(call(VQACMD_READ, bytes, 1) == 0 && bytes[0] == 'O');
    CHECK(call(VQACMD_SEEK, end, -length) == 0);
    CHECK(call(VQACMD_SEEK, current, -1) != 0);
    CHECK(call(VQACMD_SEEK, current, 0x7fffffffL) != 0);
    CHECK(call(VQACMD_SEEK, end, 1) != 0);
    header();
    CHECK(call(VQACMD_SEEKPEEK, nullptr, length) == 0);
    CHECK(call(VQACMD_READ, bytes, 1) != 0);
    CHECK(call(VQACMD_CLOSE, nullptr, 0) == 0);
}

void cached_streams()
{
    auto disk = std::make_unique<MixFileClass>("Movmd03.mix", nullptr);
    CHECK(disk->Entry_Count() == 1);
    char loose[] = "test.vqa";
    char member[] = "intro.vqa";
    for (auto* name : {loose, member}) {
        const bool packed = name == member;
        VQAClass movie(name, packed ? VQACF_PLAY_FROM_MIXFILE : 0, nullptr, nullptr, nullptr);
        check_stream(movie, packed ? &VQAClass::MixFileHandler : &VQAClass::CCFileHandler, name);
        if (packed) {
            CHECK(disk->Cache() && MixFileClass::Offset(member));
            check_stream(movie, &VQAClass::MixFileHandler, name);
        }
        CHECK(movie.Cache_VQA(4) == CACHE_NO_ERROR);
        char first[5]{};
        CHECK(movie.CacheHandler(VQACMD_READ, first, 5) != 0);
        CHECK(movie.CacheHandler(VQACMD_READ, first, 4) == 0 && !std::memcmp(first, "FORM", 4));
        CHECK(movie.Cache_VQA(8) == CACHE_NO_ERROR);
        CHECK(movie.Cache_VQA(~0UL) == CACHE_EOF);
        CHECK(movie.Cache_VQA(CACHE_REST_OF_FILE) == CACHE_EOF);
        check_stream(movie, &VQAClass::CacheHandler, name);
        // Once cached, reopening must not require the underlying file.
        if (packed) {
            // Free() drops the MIX cache but leaves disk reads available.
            disk.reset();
            CHECK(!MixFileClass::Offset(member));
        }
        CHECK(movie.Open_And_Load_Buffers() && movie.Frame_Count() == 6);
        movie.Close_And_Free_VQA();
        CHECK(movie.Open_And_Load_Buffers() && movie.Frame_Count() == 6);
    }
    VQAClass partial(loose, 0, nullptr, nullptr, nullptr);
    CHECK(partial.Cache_VQA(12) == CACHE_NO_ERROR);
    CHECK(partial.Open_And_Load_Buffers() && partial.Frame_Count() == 6);
}

void play(const char* name, bool palette = false, int expected = 6)
{
    BSurface surface(32,32,palette ? 1 : 2);
    surface.Fill(0);
    auto* h = open_clip(name, surface);
    CHECK(h && h->IsInitialized && h->VQA->Frame_Count() == expected);
    VQMovieHandle movie(h);
    CHECK(movie.Width == 16 && movie.Height == 16 && !movie.FramesLeft());
    CHECK(!h->Subtitles);
    movie.InitSubtitles(nullptr);
    const auto end = SDL_GetTicks() + 6000;
    int drawn = 0;
    while (!movie.FramesLeft()) {
        CHECK(SDL_GetTicks() < end);
        if (!movie.AdvanceFrame()) {
            SDL_Delay(2);
            continue;
        }
        CHECK(!Movie_Is_Playing() && !CurrentVQ);
        const auto* raw = static_cast<const unsigned char*>(surface.Lock());
        const auto* pixels = reinterpret_cast<const unsigned short*>(raw);
        constexpr unsigned short colours[] = {0x7c00, 0x03e0, 0x001f, 0x7fff};
        for (int y = 0; y < 16; ++y) {
            for (int x = 0; x < 16; ++x) {
                if (palette) CHECK(raw[y*32+x] == (drawn%4 == 3 ? 255 : drawn%4));
                else CHECK(pixels[y*32+x] == colours[drawn%4]);
            }
            CHECK(!raw[y*surface.Stride()+16*surface.Bytes_Per_Pixel()]);
        }
        surface.Unlock();
        if (palette) CHECK(CurrentPalette[0] == 252 && CurrentPalette[4] == 252 && CurrentPalette[8] == 252 && CurrentPalette[767] == 252);
        if (++drawn == 2) {
            movie.Pause(true);
            SDL_Delay(80);
            CHECK(h->VQA->Is_Paused() && !movie.AdvanceFrame() && h->VQA->Current_Frame() == 2);
            movie.Pause(false);
        }
    }
    CHECK(drawn == expected && !movie.AdvanceFrame());
    movie.Stop();
    CHECK(!Movie_Is_Playing());
    movie.SeekToFrame(-1);
    movie.SeekToFrame(expected);
    CHECK(movie.FramesLeft());
    for (int start : {2, 0}) {
        movie.SeekToFrame(start);
        CHECK(!movie.FramesLeft());
        const auto deadline = SDL_GetTicks() + 1500;
        while (!movie.AdvanceFrame()) {
            CHECK(!movie.FramesLeft() && SDL_GetTicks() < deadline);
            SDL_Delay(2);
        }
        CHECK(h->VQA->Current_Frame() == start + 1);
        auto* first = surface.Lock();
        if (palette) CHECK(*static_cast<const unsigned char*>(first) == start);
        else CHECK(*static_cast<const unsigned short*>(first) == (start ? 0x001f : 0x7c00));
        surface.Unlock();
    }
}

// Deny one allocation at a time while opening an ordinary audio clip.
// Leave the audio handler unset so the last attempt stops after allocation.
int budget, outstanding;
long __cdecl limited_memory(VQAHandle*, long action, void* data, long size)
{
    if (action == VQAMEM_ALLOC) {
        if (!budget--) return 0;
        data = std::malloc(size);
        CHECK(data);
        ++outstanding;
    } else if (action == VQAMEM_FREE) {
        CHECK(data && outstanding > 0);
        std::free(data);
        --outstanding;
        return 0;
    }
    return reinterpret_cast<long>(data);
}

void allocation_failures()
{
    VQAConfig config{};
    VQA_DefaultConfig(&config);
    config.MemoryHandler = limited_memory;
    config.TimerCallback = [](VQAHandle*) { return 0ul; };
    config.RefreshRate = 60;
    for (int i = 0; i < 64; ++i) {
        budget = i;
        VQAHandle* handle = nullptr;
        const long result = VQA_Open("audio.vqa", &config, &handle);
        CHECK(!handle && !outstanding);
        if (result == VQAERR_NOAHANDL) {
            CHECK(i > config.NumFrameBufs + config.NumCBBufs);
            return;
        }
        CHECK(result == VQAERR_NOMEM);
    }
    CHECK(false);
}

void lifecycle()
{
    BSurface surface(32,32,2);
    CHECK(!open_clip(nullptr, surface) && !open_clip("", surface));
    for (const char* name : {"missing.vqa", "empty.vqa", "bad.vqa", "short.vqa"}) {
        CHECK(!open_clip(name, surface) && !Movie_Is_Playing());
    }
    for (int i = 0; i < 4; ++i) {
        auto* h = open_clip("test.vqa", surface);
        CHECK(h && h->VQA && h->IsInitialized);
        h->VQA->Close_And_Free_VQA();
        h->VQA->Close_And_Free_VQA();
        CHECK(h->VQA->Get_VQA_Version() < 0);
        Movie_Destroy(h);
        Movie_Destroy(h);
        CHECK(!h->VQA && !h->Subtitles && !h->IsInitialized);
        delete h;
    }
    CHECK(!Get_Option(OPTION_NO_AUDIO));
    auto* h = open_clip("test.vqa", surface);
    CHECK(h);
    VQMovieHandle movie(h);
    movie.Stop();
    movie.Stop();
    CHECK(!Movie_Is_Playing() && movie.FramesLeft());
}

void audio()
{
    FUN_00406B10(0);
    AudioSetUp();
    CHECK(Audio_Open_Device());
    Options.VoiceVolume = 0.8f;
    auto id = ra2_test_audio_id(GetDirectSoundObject());
    Samples samples;
    CHECK(id && SDL_SetAudioPostmixCallback(id, observe, &samples));
    const auto check_samples = [&](const char* name, int frames = 6) {
        samples.high = samples.low = false;
        play(name, false, frames);
        CHECK(samples.high && samples.low);
    };
    check_samples("audio.vqa");
    check_samples("adpcm.vqa");
    check_samples("stereo.vqa");
    check_samples("prepcm.vqa");
    check_samples("zap.vqa");
    check_samples("preima.vqa");
    check_samples("long.vqa", 30);
    CHECK(SDL_SetAudioPostmixCallback(id, nullptr, nullptr));
    // Closing while the audio timer is active must release the handle
    // before the next clip is opened.
    BSurface surface(32,32,2);
    for (int i = 0; i < 5; ++i) {
        auto* h = open_clip("long.vqa", surface);
        CHECK(h);
        VQMovieHandle movie(h);
        CHECK(movie.AdvanceFrame());
        if (i == 0) {
            // Only one movie can use the audio device. A second open must
            // fail without releasing the active stream.
            CHECK(!open_clip("audio.vqa", surface));
            const auto end = SDL_GetTicks() + 1000;
            while (!movie.AdvanceFrame()) {
                CHECK(SDL_GetTicks() < end);
                SDL_Delay(2);
            }
        }
        SDL_Delay(20);
    }
    Audio_Shutdown();
}
void fitted(const char* name, int width, int height, int w, int h)
{
    BSurface surface(800, 600, 2);
    surface.Fill(0);
    auto* handle = open_clip(name, surface);
    CHECK(handle && handle->BufferedFrame && handle->IsInitialized);
    VQMovieHandle movie(handle);
    CHECK(movie.Width == width && movie.Height == height);
    const int x0 = (800-w)/2, y0 = (600-h)/2;
    CHECK(handle->InitialRect == Rect(0,0,w,h) && handle->StretchRect == Rect(x0,y0,w,h));
    CHECK(!handle->VQA->Set_Draw_Buffer(nullptr, width-4, height));
    CHECK(!handle->VQA->Set_Draw_Buffer(nullptr, width, height, 0, 1));
    movie.SetPosition(x0,y0);
    int frames = 0;
    const auto end = SDL_GetTicks() + 5000;
    while (!movie.FramesLeft()) {
        CHECK(SDL_GetTicks() < end);
        if (!movie.AdvanceFrame()) {
            SDL_Delay(2);
            continue;
        }
        const auto* buffer = static_cast<const unsigned short*>(surface.Lock());
        CHECK(buffer);
        for (int y : {0, h/2-1, h/2, h-1}) {
            for (int x : {0, w/2-1, w/2, w-1}) {
                const auto p = buffer[(y0+y)*800+x0+x];
                // The VQA fixture changes colour at a block boundary. A
                // 540-line frame has 135 rows of 4x4 blocks, so its lower
                // quadrants begin on line 268, not at the midpoint.
                const int bx = (2*x+1)*width/(8*w);
                const int by = (2*y+1)*height/(8*h);
                const int colour = ((by >= height/8)*2 + (bx >= width/8) + frames) % 4;
                const int mask = (bool(p & 0xf800) << 2) | (bool(p & 0x07e0) << 1) | bool(p & 0x001f);
                if (mask != (colour == 3 ? 7 : 4 >> colour))
                    std::fprintf(stderr, "%s frame %d at (%d,%d) saw %04x, expected channel %d\n",
                                 name, frames, x, y, unsigned(p), colour);
                CHECK(bool(p & 0xf800) == (colour == 0 || colour == 3));
                CHECK(bool(p & 0x07e0) == (colour == 1 || colour == 3));
                CHECK(bool(p & 0x001f) == (colour == 2 || colour == 3));
            }
        }
        if (x0) CHECK(buffer[x0-1] == 0 && buffer[800-x0] == 0);
        if (y0) CHECK(buffer[y0*800-1] == 0 && buffer[(600-y0)*800] == 0);
        surface.Unlock();
        ++frames;
    }
    CHECK(frames == 3);
}

void caption_rows()
{
    BSurface frame(32,32,2);
    frame.Fill(0);
    auto* h = open_clip("rows.vqa", frame);
    CHECK(h && h->Subtitles && h->Subtitles->SubSurface);
    VQMovieHandle movie(h);
    auto* titles = h->Subtitles;
    // The test font advances 11 pixels per line. The top stroke of the
    // first glyph is at X=316 for centered 中A and X=319 for centered 文.
    const auto pixel = [&](int line, int x) {
        return titles->SubSurface->Get_Pixel(Point2D(x, (line - 1) * 11));
    };
    // Advance the caption clock directly at 60 ticks per second.
    titles->Process(0);
    CHECK(pixel(3, 316) == 0xf800 && pixel(10, 319) == 0x07e0);
    movie.SeekToFrame(0);
    CHECK(!titles->mActiveSubTitle && !pixel(3, 316) && !pixel(10, 319));
    titles->Process(0);
    CHECK(pixel(3, 316) == 0xf800 && pixel(10, 319) == 0x07e0);
    titles->Process(30);
    CHECK(titles->mActiveSubTitle && pixel(3, 316) == 0xf800 && !pixel(10, 319));
    titles->Process(60);
    CHECK(!titles->mActiveSubTitle && !pixel(3, 316) && !pixel(10, 319));

    // A shorter caption replaces the previous text on the same line.
    // Expiring the replacement must not bring back the longer caption.
    titles->Process(75);
    CHECK(pixel(3, 316) == 0xf800);
    titles->Process(90);
    CHECK(!pixel(3, 316) && pixel(3, 319) == 0x07e0);
    titles->Process(105);
    CHECK(!titles->mActiveSubTitle && !pixel(3, 316) && !pixel(3, 319));
}

void captions(bool test_bink)
{
    ra2::game::ScopedText text;
    CHECK(text.loaded());
    Prep_Direct_Draw();
    CHECK(DirectDrawObject && Set_Video_Mode(MainWindow, 320, 200, 16));
    std::unique_ptr<DSurface> screen(DSurface::Create_Primary());
    CHECK(screen);
    VisibleSurface = screen.get();
    fitted("wide.vqa", 864, 432, 800, 400);
    fitted("tall.vqa", 432, 864, 300, 600);
    fitted("large.vqa", 960, 540, 800, 450);
    caption_rows();
    {
        BSurface frame(32,32,2);
        frame.Fill(0);
        auto* h = open_clip("caption.vqa", frame);
        CHECK(h && h->Subtitles && h->Subtitles->SubSurface);
        VQMovieHandle movie(h);
        auto* subtitles = h->Subtitles;
        const auto end = SDL_GetTicks() + 2500;
        bool red = false, green = false;
        while (!movie.FramesLeft()) {
            CHECK(SDL_GetTicks() < end);
            if (!movie.AdvanceFrame()) {
                SDL_Delay(2);
                continue;
            }
            const auto& rect = subtitles->CaptionRect;
            const auto* active = subtitles->mActiveSubTitle;
            if (!active) continue;
            const auto pixel = subtitles->SubSurface->Get_Pixel(Point2D(rect.X + 4, rect.Y));
            if (!wcscmp(active->Get_Caption(), L"中A"))
                red |= rect.X == 312 && rect.Y == 242 && pixel == 0xf800;
            if (!wcscmp(active->Get_Caption(), L"文"))
                green |= rect.X == 315 && rect.Y == 242 && pixel == 0x07e0;
        }
        CHECK(red && green);
        movie.SeekToFrame(0);
        CHECK(!subtitles->mActiveSubTitle && !subtitles->CaptionRect.Width);
        CHECK(movie.AdvanceFrame() && subtitles->mActiveSubTitle);
        CHECK(!wcscmp(subtitles->mActiveSubTitle->Get_Caption(), L"中A"));
    }
    screen->Fill(0);
    SidebarSurface = screen.get();
    Play_Ingame_Movie("empty", false);
    CHECK(!Has_Ingame_Movies());
    Play_Ingame_Movie("test", true);
    CHECK(Has_Ingame_Movies());
    auto* radar = IngameVQ[0];
    CHECK(radar && radar->Width == 16 && radar->Height == 16 && radar->State);
    radar->SetPosition(6, 7);
    Pause_Ingame_Movie(true);
    CHECK(!radar->AdvanceFrame());
    Pause_Ingame_Movie(false);
    radar->SeekToFrame(2);
    CHECK(radar->AdvanceFrame());
    CHECK(screen->Get_Pixel(Point2D(21,22)) == 0x001f);
    CHECK(screen->Get_Pixel(Point2D(6,7)) == 0x001f);
    CHECK(screen->Get_Pixel(Point2D(0,0)) == 0);
    Stop_Ingame_Movie();
    CHECK(!Has_Ingame_Movies());
    screen->Fill(0);
    Play_Ingame_Movie("pal", true);
    CHECK(Has_Ingame_Movies());
    radar = IngameVQ[0];
    radar->SetPosition(6, 7);
    CHECK(radar->AdvanceFrame());
    CHECK(screen->Get_Pixel(Point2D(6,7)) == 0xf800);
    CHECK(screen->Get_Pixel(Point2D(21,22)) == 0xf800);
    CHECK(!screen->Get_Pixel(Point2D(5,7)) && !screen->Get_Pixel(Point2D(22,22)));
    Stop_Ingame_Movie();
    SidebarSurface = nullptr;
    {
        DSurface hidden(320,200,true);
        HiddenSurface = &hidden;
        FUN_00406B10(0);
        const auto before = ra2::window::presentations();
        Play_Movie_Simple("test");
        // One initial clear and six distinct frames.
        CHECK(ra2::window::presentations() >= before + 7);
        CHECK(hidden.Get_Pixel(Point2D(0,0)) == 0x07c0);
        CHECK(screen->Get_Pixel(Point2D(0,0)) == 0x07c0);
        Play_Movie_Simple("pal");
        CHECK(hidden.Get_Pixel(Point2D(0,0)) == 0x07e0);
        CHECK(hidden.Get_Pixel(Point2D(15,15)) == 0x07e0);
        CHECK(screen->Get_Pixel(Point2D(0,0)) == 0x07e0);
        CHECK(screen->Get_Pixel(Point2D(319,199)) == 0x07e0);
        Play_Movie_Simple("caption");
        CHECK(screen->Get_Pixel(Point2D(159,187)) == 0x07e0);
        CHECK(!Movie_Is_Playing());
        // Scenario playback uses a second surface and the fullscreen callback.
        DSurface alternate(320,200,true);
        AlternateSurface = &alternate;
        VisibleRect = screen->Get_Rect();
        WWMouseClass mouse(screen.get(), MainWindow);
        MouseCursor = &mouse;
        AudioSetUp();
        CHECK(Audio_Open_Device());
        const auto start = ra2::window::presentations();
        Play_Movie("screen", THEME_NONE, false, false, true);
        CHECK(screen->Get_Pixel(Point2D(0,0)) == 0x07c0);
        CHECK(ra2::window::presentations() >= start + 7);
        CHECK(screen->Get_Pixel(Point2D(319,199)) == 0x07c0);
        Play_Movie("letter", THEME_NONE, false, false, true);
        CHECK(screen->Get_Pixel(Point2D(0,39)) == 0);
        CHECK(screen->Get_Pixel(Point2D(0,40)) == 0x001f);
        CHECK(screen->Get_Pixel(Point2D(319,159)) == 0x001f);
        CHECK(screen->Get_Pixel(Point2D(319,160)) == 0);
        CHECK(screen->Get_Pixel(Point2D(156,187)) == 0x07e0);
        CHECK(screen->Get_Pixel(Point2D(157,188)) == 0x0841);
        Play_Movie("letterend", THEME_NONE, false, false, true);
        CHECK(screen->Get_Pixel(Point2D(156,187)) == 0);
        CHECK(screen->Get_Pixel(Point2D(157,188)) == 0);
        CHECK(screen->Get_Pixel(Point2D(160,100)) == 0x07c0);
        Play_Movie("fullpal", THEME_NONE, false, false, true);
        for (int y : {0, 199})
            for (int x : {0, 319})
                CHECK(screen->Get_Pixel(Point2D(x,y)) == 0x07e0);
        CHECK(!Movie_Is_Playing());
        if (test_bink) {
            // The Bink player waits inside Play_Movie(), independently of
            // the menu viewer. It must yield while waiting for a new frame.
            const auto frames = ra2::window::presentations();
            const int passes = MessageLoopCount;
            const auto start_ms = SDL_GetTicks();
            const auto cpu = std::clock();
            Play_Movie("sync", THEME_NONE, false, false, true);
            const auto elapsed = SDL_GetTicks() - start_ms;
            const int loops = MessageLoopCount - passes;
            std::fprintf(stderr, "Bink playback: %llu ms, %.1f ms CPU, %d loop passes, %llu presentations\n",
                         (unsigned long long)elapsed, 1000.0 * (std::clock() - cpu) / CLOCKS_PER_SEC, loops,
                         (unsigned long long)(ra2::window::presentations() - frames));
            CHECK(elapsed >= 1000 && loops > 0 && Uint64(loops) < 2 * elapsed + 100);
            CHECK(ra2::window::presentations() > frames + 1);
            CHECK(screen->Get_Pixel(Point2D(160,100)) != 0);
            CHECK(screen->Get_Pixel(Point2D(0,0)) == 0);
        }
        MouseCursor = nullptr;
        AlternateSurface = nullptr;
        HiddenSurface = nullptr;
        Audio_Shutdown();
    }
    VisibleSurface = nullptr;
    screen.reset();
    Reset_Video_Mode();
}
} // namespace

int main(int argc, char** argv)
{
    if (argc == 2 && !SDL_strcmp(argv[1], "--check-disk-driver")) {
        for (int i = 0; i < SDL_GetNumAudioDrivers(); ++i)
            if (!SDL_strcmp(SDL_GetAudioDriver(i), "disk")) return 0;
        return 77;
    }
    ra2::EngineComponents components;
    CHECK(components);
    CD::Set_Required_Disk(DISK_LOCAL);
    CHECK(ra2::platform::set_game_directory(".") && ra2::window::initialize());
    WNDCLASSA wc{};
    wc.lpfnWndProc = procedure;
    wc.lpszClassName = "vqa-test";
    wc.hInstance = GetModuleHandleA(nullptr);
    CHECK(RegisterClassA(&wc));
    MainWindow = CreateWindowExA(0, wc.lpszClassName, "VQA", 0, 0, 0, 320, 200, nullptr, nullptr, wc.hInstance, nullptr);
    CHECK(MainWindow);
    KeyboardClass keyboard;
    Keyboard = &keyboard;
    GameInFocus = true;
    allocation_failures();
    lifecycle();
    cached_streams();
    play("test.vqa");
    play("packed.vqa");
    play("vptr.vqa");
    play("pal.vqa", true);
    audio();
    captions(argc == 2 && !SDL_strcmp(argv[1], "--bink"));
    {
        BSurface surface(32,32,2);
        auto* h = open_clip("test.vqa", surface);
        CHECK(h);
        VQMovieHandle movie(h);
        CHECK(PostMessageA(MainWindow, WM_CLOSE, 0, 0));
        movie.Stop();
        CHECK(!MainWindow && !CurrentVQ && !Movie_Is_Playing());
    }
    Keyboard = nullptr;
    ra2::window::shutdown();
    std::puts("VQA palette, high colour, LCW, PCM, ADPCM, captions, radar, fullscreen, seek and close OK");
}
