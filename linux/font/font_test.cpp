// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>

#include "always.h"
#include "bsurface.h"
#include "cd.h"
#include "components.h"
#include "dsurface.h"
#include "game_directory.h"
#include "mixfile.h"
#include "movies.h"
#include "msanim.h"
#include "msbinkanim.h"
#include "msfont.h"
#include "keyboard.h"
#include "winstub.h"
#include "_surface.h"
#include "window.h"
#include "scoped_text.h"
#include "localization.h"
#include "ra2_wide.h"
#include "stringtable.h"
#include "subtitle.h"

#define CHECK(condition) do { if (!(condition)) { \
    std::fprintf(stderr, "font check %d: %s\n", __LINE__, #condition); return false; \
} } while (0)

extern KeyboardClass* Keyboard;
extern bool WindowedMode;
bool check_menu_text();
void __fastcall Play_Ingame_Movie(char const*, bool);
void __fastcall Pause_Ingame_Movie(bool);
bool Has_Ingame_Movies();
void Stop_Ingame_Movie();

namespace {
constexpr unsigned short ink = 0xffcc, shadow = 0x5842;
constexpr int width = 48, height = 36;
using Pixels = std::array<unsigned short, width * height>;

bool check_text()
{
    ra2::game::ScopedText ui;
    CHECK(ui.loaded());
    auto* font = BitFont::Instance;
    auto* text = BitText::Instance;
    { ra2::game::ScopedText nested; CHECK(nested.loaded()); }
    CHECK(BitFont::Instance == font && BitText::Instance == text);
    CHECK(font->InternalPTR->ValidSymbolCount == 8);
    CHECK(font->Char_Pixel_Width(L'A') == 5 && font->Char_Pixel_Width(L'中') == 9);
    CHECK(StringTable::LoadFile("local.str"));
    struct Unload { ~Unload() { StringTable::Unload(); } } unload;
    char* extra = nullptr;
    auto* line = StringTable::LoadString("ui:test", &extra, __FILE__, __LINE__);
    CHECK(line && !wcscmp(line, L"A中文 B") && extra && !strcmp(extra, "voice"));
    CHECK(!StringTable::FindString("GUI:Unknown", &extra) && !extra);
    int w = 0, h = 0;
    CHECK(font->GetTextDimension(line, &w, &h, 0) && w == 36 && h == 11);
    CHECK(font->Bold_Text_Dimensions(line, &w, &h, 0) && w == 41 && h == 11);
    CHECK(font->Chars_In_Width(line, 16, 0, 1) == 2);
    Pixels pixels{};
    BSurface out(width, height, 2, pixels.data());
    auto pixel = [&](int x, int y) { return pixels.at(y * width + x); };
    font->SetColor(ink);
    font->SetShadowColor(shadow);
    // The original bitmap font contains no astral glyphs. All measuring
    // and drawing paths must agree on one replacement glyph per character.
    const int advance = font->String_Pixel_Width(L"?", 0);
    CHECK(advance > 0 && font->String_Pixel_Width(L"𠀀", 0) == advance);
    CHECK(font->Chars_In_Width(L"𠀀X", 40, 1, 0) == 0);
    CHECK(font->Chars_In_Width(L"A𠀀X", 40, 2, 0) == 1);
    CHECK(font->Chars_In_Width(L"𠀀X", advance, 0, 1) == 2);
    CHECK(font->GetTextDimension(L"𠀀𠀀", &w, &h, advance) && w == advance && h == 22);
    CHECK(text->Print(font, &out, L"𠀀", 0, 0, 2, 0) == advance);
    const auto fallback = pixels;
    pixels.fill(0);
    CHECK(text->DrawText(font, &out, L"?", 0, 0, 0, 0, 0, 0, 0));
    CHECK(pixels == fallback);
    pixels.fill(0);
    CHECK(text->DrawText(font, &out, L"𠀀", 0, 0, 0, 0, 0, 0, 0));
    CHECK(pixels == fallback);
    pixels.fill(0);
    CHECK(text->Print(font, &out, line, 1, 2, 0, 0) == 37);
    CHECK(pixel(3, 2) == ink && pixel(7, 2) == 0 && pixel(11, 2) == ink);
    CHECK(pixel(7, 4) == ink && pixel(15, 4) == ink && pixel(16, 4) == 0);
    CHECK(pixel(17, 4) == ink && pixel(25, 4) == ink && pixel(31, 2) == ink);
    const auto rendered = pixels;
    CHECK(font->Load("table.fnt"));
    pixels.fill(0);
    CHECK(text->DrawText(font, &out, line, 1, 2, 0, 0, 0, 0, 0));
    CHECK(rendered == pixels);
    CHECK(!out.Is_Locked());
    pixels.fill(0);
    LTRBStruct crop{3, 5, 8, 6};
    font->SetBounds(&crop);
    CHECK(text->PrintChar(font, &out, L'中', 0, 3) == 10);
    CHECK(pixel(3, 5) == ink && pixel(8, 6) == ink);
    CHECK(std::count(pixels.begin(), pixels.end(), ink) == 8);
    font->SetBounds(nullptr);
    pixels.fill(0);
    CHECK(text->DrawShadow(font, &out, L"A", 1, 1, 0, 0, 0, 0, 0));
    CHECK(pixel(3, 1) == ink && pixel(6, 9) == shadow);
    pixels.fill(0);
    CHECK(text->DrawBold(font, &out, L"中", 0, 0, 0, 0, 0, 0, 0));
    CHECK(pixel(4, 0) == ink && pixel(5, 0) == ink && pixel(9, 2) == ink);
    pixels.fill(0);
    CHECK(font->GetTextDimension(L"中文", &w, &h, 10) && w == 10 && h == 22);
    CHECK(text->DrawText(font, &out, L"中文", 0, 0, 10, 22, 0, 0, 0));
    CHECK(pixel(0, 2) == ink && pixel(0, 13) == ink && pixel(10, 2) == 0);
    pixels.fill(0);
    CHECK(font->GetTextDimension(L"A B\r\n中文", &w, &h, 10) && w == 10 && h == 44);
    CHECK(text->DrawText(font, &out, L"A B\r\n中文", 0, 0, 10, 33, 0, 0, 0));
    CHECK(pixel(2, 0) == ink && pixel(0, 11) == ink && pixel(4, 22) == ink && pixel(4, 33) == 0);
    pixels.fill(0);
    CHECK(text->DrawText(font, &out, L"中", 0, 0, 20, 0, 1, 0, 0));
    CHECK(pixel(9, 0) == ink && pixel(4, 0) == 0);
    pixels.fill(0);
    CHECK(text->DrawText(font, &out, L"中", 0, 0, 20, 0, 2, 0, 0));
    CHECK(pixel(14, 0) == ink && pixel(4, 0) == 0);
    pixels.fill(0);
    CHECK(text->PrintChar(font, &out, L'中', -4, -2) == 6);
    CHECK(pixel(0, 0) == ink && pixel(4, 0) == ink && pixel(5, 0) == 0);
    CHECK(!font->Load("short.fnt") && font->Char_Pixel_Width(L'中') == 9);
    CHECK(font->Load("sparse.fnt"));
    font->Widen_Space();
    CHECK(font->String_Pixel_Width(L"A", 0) > 1);
    CHECK(!out.Is_Locked());
    return true;
}

bool check_match_messages()
{
    CHECK(StringTable::LoadFile("match.str"));
    struct Unload { ~Unload() { StringTable::Unload(); } } unload;
    // HouseClass and the multiplayer dialogs use a single UTF-16 player
    // name with VC6's %s convention. Match their 80-unit destination.
    constexpr struct { const char* key; const wchar_t* english; const wchar_t* chinese; bool name; } lines[] = {
        {"TXT_COMPUTER", L"Computer", L"电脑", false},
        {"TXT_PLAYER_DEFEATED", L"蓝方 was defeated", L"蓝方 已战败", true},
        {"TXT_VICTORIOUS", L"Victory", L"胜利", false},
        {"TXT_LOST", L"Defeat", L"战败", false},
        {"TXT_LEFT_GAME", L"蓝方 left the game", L"蓝方 已离开游戏", true},
        {"TXT_CONNECTION_LOST", L"Lost connection to 蓝方", L"与 蓝方 的连接已中断", true},
    };
    for (const auto& line : lines) {
        auto check = [&](const wchar_t* format, const wchar_t* expected) {
            CHECK(format);
            const auto* token = wcschr(format, L'%');
            if (!line.name) return !token && !wcscmp(format, expected);
            CHECK(token && token[1] == L's' && !wcschr(token + 2, L'%'));
            wchar_t message[80]{};
            CHECK(swprintf(message, format, L"蓝方") > 0 && !wcscmp(message, expected));
            return true;
        };
        CHECK(check(StringTable::LoadString(line.key, nullptr, __FILE__, __LINE__), line.english));
        if (ra2::i18n::chinese()) {
            const auto translation = ra2::i18n::lookup(line.key);
            wchar_t format[80]{};
            CHECK(!translation.empty() && ra2_mb_to_wide(translation.data(), -1, format, 80) > 0);
            CHECK(check(format, line.chinese));
        }
    }
    return true;
}

bool check_language_pack()
{
    // A failed lookup must allow the following attempt from the loaded MIX.
    CHECK(!StringTable::LoadFile("absent.str"));
    CHECK(!StringTable::LoadFile("short.str"));
    MixFileClass language("LANG.MIX", nullptr);
    CHECK(language.Entry_Count() == 2);
    BitFont packed("PACK.FNT");
    CHECK(packed.Char_Pixel_Width(L'文') == 9);
    for (const char* file : {"PACK.str", "local.str"}) {
        CHECK(StringTable::LoadFile(file));
        auto* line = StringTable::LoadString("UI:TEST", nullptr, __FILE__, __LINE__);
        CHECK(line && !wcscmp(line, L"A中文 B"));
        StringTable::Unload();
    }
    return true;
}

bool check_subtitles()
{
    ra2::game::ScopedText video;
    DSurface::RedRight = 11;
    DSurface::GreenRight = 5;
    DSurface::BlueRight = 0;
    DSurface::RedLeft = 3;
    DSurface::GreenLeft = 2;
    DSurface::BlueLeft = 3;
    std::unique_ptr<MovieSubtitles> subs(Subtitles_Open("Sample.bik"));
    CHECK(subs && subs->SubSurface && subs->mSubTitles);
    CHECK(!subs->Process(5) && subs->Process(6));
    CHECK(subs->mActiveSubTitle && !wcscmp(subs->mActiveSubTitle->Get_Caption(), L"中A"));
    CHECK(subs->CaptionRect.X == 312 && subs->CaptionRect.Y == 11);
    CHECK(subs->SubSurface->Get_Pixel(Point2D(316, 11)) == 0xf800);
    CHECK(subs->SubSurface->Get_Pixel(Point2D(317, 12)) == 0x0841);
    CHECK(!subs->Process(17) && subs->Process(18));
    CHECK(subs->CaptionRect.X == 630 && subs->CaptionRect.Y == 22);
    CHECK(subs->SubSurface->Get_Pixel(Point2D(316, 11)) == 0);
    CHECK(subs->SubSurface->Get_Pixel(Point2D(317, 12)) == 0);
    CHECK(subs->SubSurface->Get_Pixel(Point2D(634, 22)) == 0x07e0);
    CHECK(!subs->Process(29) && subs->Process(30) && !subs->mActiveSubTitle);
    CHECK(subs->SubSurface->Get_Pixel(Point2D(634, 22)) == 0);
    CHECK(subs->mSubTitleIndex == 2);
    subs->Reset();
    CHECK(subs->Process(6) && subs->mSubTitleIndex == 1);
    subs->Reset();
    CHECK(!subs->mActiveSubTitle && !subs->CaptionRect.Width);
    CHECK(subs->SubSurface->Get_Pixel(Point2D(316, 11)) == 0);
    CHECK(subs->SubSurface->Get_Pixel(Point2D(317, 12)) == 0);
    return true;
}

bool check_animated_font()
{
    struct ReleaseShapes {
        ~ReleaseShapes()
        {
            SHPUnloadAll();
            SHPFreeAll();
            MixFileClass::DestroyCache();
        }
    } release;
    MSFont animated;
    Pixels pixels{};
    BSurface out(width, height, 2, pixels.data());
    auto pixel = [&](int x, int y) { return pixels.at(y * width + x); };
    CHECK(animated.Get_Font_Height() == 9 && animated.Get_Color() == 0x001f);
    CHECK(animated.Get_Character_Width(L'-') == 4 && animated.Get_Character_Width(L'A') == 6);

    // The animation may be created before GAME.FNT is available.
    CHECK(!BitFont::Instance && !BitText::Instance);
    CHECK(animated.Get_Character_Width(L'中') == animated.Get_Character_Width(L'?'));
    animated.Draw_Character(&out, L'?', 0, 0, 2, false);
    const auto question = pixels;
    CHECK(pixel(1, 0) == 0x001f);
    pixels.fill(0);
    animated.Draw_Character(&out, L'中', 0, 0, 2, false);
    CHECK(pixels == question);

    ra2::game::ScopedText ui;
    CHECK(ui.loaded());
    auto* font = BitFont::Instance;
    font->SetColor(ink);
    font->Set_Tab_Origin(23);
    font->SetClipMode(false);
    LTRBStruct crop{1, 1, 2, 2};
    font->SetBounds(&crop);
    CHECK(animated.Get_Character_Width(L'中') == 10 && animated.Get_String_Width(L"中-A") == 20);
    const unsigned short colors[] = {0xf800, 0x07e0, 0x001f};
    for (int frame = 0; frame < 3; ++frame) {
        pixels.fill(0);
        animated.Draw_String(&out, L"中-A", 0, 0, frame);
        CHECK(pixel(4, 0) == 0x001f && pixel(0, 2) == 0x001f && pixel(8, 2) == 0x001f);
        CHECK(pixel(9, 2) == 0 && pixel(10, 4) == colors[frame] && pixel(12, 4) == colors[frame]);
        CHECK(pixel(13, 4) == 0 && pixel(16, 0) == colors[frame]);
        CHECK(!out.Is_Locked() && font->Color == ink && font->field_20 == 23);
        CHECK(!font->field_41 && font->Bounds.Left == 1 && font->Bounds.Right == 2);
    }
    // A missing wide glyph whose low byte is 'A' must not draw an A.
    pixels.fill(0);
    animated.Draw_Character(&out, L'\u4e41', 0, 0, 2, false);
    CHECK(pixels == question);
    // FULLFNT3.PAL is absent. The bitmap font still has its own colour.
    MSFont no_palette(false);
    pixels.fill(0);
    no_palette.Draw_String(&out, L"中", 0, 0, 2);
    CHECK(no_palette.Get_String_Width(L"中") == 10 && pixel(4, 0) == ink);
    return true;
}

bool check_screen(bool movie_test)
{
    KeyboardClass keyboard;
    struct Cleanup {
        ~Cleanup()
        {
            SidebarSurface = nullptr;
            VisibleSurface = nullptr;
            PaletteSurface = nullptr;
            Reset_Video_Mode();
            if (MainWindow) DestroyWindow(MainWindow);
            Keyboard = nullptr;
            ra2::window::shutdown();
        }
    } cleanup;
    CHECK(ra2::window::initialize());
    ProgramInstance = GetModuleHandleA(nullptr);
    MainThread = reinterpret_cast<HANDLE>(GetCurrentThreadId());
    Keyboard = &keyboard;
    WindowedMode = GameInFocus = true;
    Create_Main_Window(ProgramInstance, SW_SHOWNORMAL, 800, 600);
    CHECK(MainWindow);
    Prep_Direct_Draw();
    CHECK(DirectDrawObject && Set_Video_Mode(MainWindow, 800, 600, 16));
    std::unique_ptr<DSurface> screen(DSurface::Create_Primary());
    VisibleSurface = screen.get();
    CHECK(VisibleSurface && !HiddenSurface);
    if (!movie_test) return check_animated_font();
    ra2::game::ScopedText captions;
    // Both map selection and the in-game radar may request optional movies.
    // A missing animation or a failed decoder must leave the next cue usable.
    Rect area(0, 0, 16, 16);
    MSBinkAnim missing(Wstring("absent.bik"), screen.get(), nullptr, area, true);
    CHECK(missing.Has_Finished() && missing.Advance(screen.get(), area));
    SidebarSurface = screen.get();
    CHECK(!Has_Ingame_Movies());
    Play_Ingame_Movie("unfinished", false);
    CHECK(!Has_Ingame_Movies());
    Play_Ingame_Movie("radar", false);
    CHECK(Has_Ingame_Movies());
    auto* radar = IngameVQ[0];
    CHECK(radar && radar->Width == 16 && radar->Height == 16 && radar->Timing() == 41);
    radar->SetPosition(5, 7);
    Pause_Ingame_Movie(true);
    CHECK(!radar->AdvanceFrame());
    Pause_Ingame_Movie(false);
    radar->SeekToFrame(4);
    CHECK(radar->AdvanceFrame() && screen->Get_Pixel(Point2D(6, 8)) != 0);
    Stop_Ingame_Movie();
    CHECK(!Has_Ingame_Movies());
    SidebarSurface = nullptr;
    std::puts("ra2: optional map video skipped, radar recovered, paused and drew the next clip");
    BinkHandle movie("clip.bik");
    CHECK(movie.Bink && movie.Subtitles && movie.DrawSurface == VisibleSurface);
    CHECK(movie.Frame_Time() == 41 && movie.Current_Time() == 0);
    const auto start = GetTickCount();
    while (!movie.Render_Frame() && GetTickCount() - start < 3000) Sleep(1);
    CHECK(movie.Current_Time() >= 2 && movie.Subtitles->mActiveSubTitle);
    const int x = movie.DestRect.X;
    const int y = movie.DestRect.Y;
    CHECK(screen->Get_Pixel(Point2D(x + 4, y + 3)) == 0xf800);
    CHECK(screen->Get_Pixel(Point2D(x + 3, y + 3)) != 0xf800);
    // 24 fps has 2.5 subtitle ticks per frame.
    movie.FUN_00432BD0(4);
    CHECK(movie.Current_Time() == 10 && !movie.Subtitles->mActiveSubTitle);
    CHECK(movie.Render_Frame());
    auto* active = movie.Subtitles->mActiveSubTitle;
    CHECK(active && !wcscmp(active->Get_Caption(), L"文"));
    CHECK(screen->Get_Pixel(Point2D(x + 7, y + 3)) == 0x07e0);
    movie.FUN_00432BD0(0);
    CHECK(movie.Render_Frame());
    CHECK(screen->Get_Pixel(Point2D(x + 4, y + 3)) == 0xf800);
    std::puts("ra2: BinkHandle rendered Chinese captions and refreshed them after seeking");
    return true;
}
} // namespace

int main(int argc, char** argv)
{
    ra2::EngineComponents components;
    if (!components || !ra2::platform::set_game_directory(".")) return 1;
    CD::Set_Required_Disk(DISK_LOCAL);
    if (argc == 2 && !strcmp(argv[1], "--empty")) {
        ra2::game::ScopedText text;
        std::unique_ptr<MovieSubtitles> none(Subtitles_Open("SAMPLE.bik"));
        return text.loaded() || none ? 1 : 0;
    }
    if (!check_match_messages()) return 1;
    if (argc == 2 && !strcmp(argv[1], "--menu")) return check_menu_text() ? 0 : 1;
    if (argc == 2 && !strcmp(argv[1], "--movie")) return check_screen(true) ? 0 : 1;
    if (!check_text() || !check_language_pack() || !check_subtitles() ||
        !check_screen(false) || BitFont::Instance || BitText::Instance) return 1;
    std::puts("ra2: CSF, both GAME.FNT formats, English and Chinese text, RGB565 captions");
    return 0;
}
