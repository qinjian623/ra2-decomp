// SPDX-License-Identifier: GPL-3.0-or-later
// A freestanding Linux i386 executable, using no CRT or Windows libraries.
#include "iso_state.h"
#include "shroud.h"

using Byte = unsigned char;
using Word = unsigned short;

struct Stream {
    const Byte *src;
    short *dest;
    unsigned packed, unpacked;
    struct Channel {
        int sample, prediction, difference;
        Word buffer, code, step, index;
    } channel[2];
    Word bits, channels;
};
struct Voxel {
    const int *start, *end;
    const Byte *data;
    int index, dx, dy;
    short matrix[4][3];
    Byte x, y, z;
};
struct Blit {
    void *vtable;
    const Word *table;
    Word mask;
};
struct Point {
    int height, flags;
};
static_assert(sizeof(Stream) == 60 && sizeof(Voxel) == 52 && sizeof(Blit) == 12);

extern "C" {
// The same data storage provided by the game when linking its C++ objects.
int FPU_FLAG;
Point *DeformPoints;
Word *HicolorTable;
Byte *InterpolationPalette;
Byte PaletteInterpolationTable[256][256];
short VoxelPixelDeltaTable[256][2];
Byte VoxelNormalTranslateTable[256], VoxelDrawBuffer[65536], VoxelPaletteTranslateTable[32][256];

extern const unsigned sin_tab[];
extern Byte UseMMX, HasCMOV;
extern int DeformPointWidth, DeformPointHeight;
int Detect_MMX_Availability();
int Detect_CMOV_Availability();
void set_control_word();
int Clip_Rect(int *, int *, int *, int *, int, int);
int Confine_Rect(int *, int *, int, int, int, int);
unsigned AudioUnzap(const Byte *, Byte *, unsigned);
unsigned Decompress_Frame(const Byte *, Byte *, unsigned);
unsigned OLD_VQA_LCW_Uncompress(const Byte *, Byte *, int);
unsigned VQA_LCW_Uncompress(const Byte *, Byte *, int);
void sosCODECInitStream(Stream *);
unsigned sosCODECDecompressData(Stream *, int);
void General_sosCODECInitStream(Stream *);
unsigned General_sosCODECDecompressData(Stream *, int);
void VQA_sosCODECInitStream(void *);
unsigned VQA_sosCODECDecompressData(const Byte *, short *, int, int, int, void *);
void ASM_UnVQ_4x2(const Byte *, const Byte *, Byte *, int, int, int);
void Draw_Voxel_Regular_ASM(Voxel *);
void Brighten_Color_565(const Byte *, Word *, int, int, int, int);
void Iso_Blit_Asm2(IsoBlitState *);
void __attribute__((thiscall)) ra2_msvc_blit50(const Blit *, Word *, const Byte *, int, int,
                                               void *, void *, int, int);
int ra2_legacy_ripple(int, int, int, int);
}

// The fixtures fit in a single byte of nonzero exit codes.
#define CHECK(expr) do { if (!(expr)) return __LINE__ - 64; } while (false)

static int check_shroud()
{
    struct Position { int X, Y; };
    struct Rect { int X, Y, Width, Height; };
    struct AlphaRing {
        Word pixels[15];
        unsigned Get_Buffer_Width() { return 5; }
        unsigned Get_Buffer_Offset(Position pos) {
            return reinterpret_cast<unsigned>(pixels + (12 + pos.X + pos.Y * 5) % 15);
        }
        unsigned Wrap_Overflow(unsigned at) {
            return at < reinterpret_cast<unsigned>(pixels + 15) ? at : at - sizeof(pixels);
        }
    };
    static AlphaRing alpha;
    static const Byte image[] = {1, 2, 3, 4, 5, 0xfe, 255, 8, 9, 10, 11, 12};
    for (Word &p : alpha.pixels)
        p = 127;
    Position point{-2, 19};
    Rect frame{2, 0, 4, 3};
    ra2::raster::draw_shroud(alpha, 20, point, Rect{1, 20, 3, 2}, frame, image);
    CHECK(alpha.pixels[12] == 127 && alpha.pixels[13] == 127);
    CHECK(alpha.pixels[14] == 255 && alpha.pixels[0] == 8);
    CHECK(alpha.pixels[2] == 127 && alpha.pixels[3] == 10);
    CHECK(alpha.pixels[4] == 11 && alpha.pixels[5] == 12);
    ra2::raster::draw_shroud(alpha, 20, point, Rect{4, 20, 1, 2}, frame, image);
    CHECK(alpha.pixels[1] == 127 && alpha.pixels[6] == 127);
    return 0;
}

static int tests()
{
    CHECK(sin_tab[0] == 0 && sin_tab[1] == 0x3a490fd9);
    CHECK(Detect_MMX_Availability() == UseMMX);
    CHECK(Detect_CMOV_Availability() == HasCMOV);
    Word cw;
    asm volatile("fnstcw %0" : "=m"(cw));
    set_control_word();
    CHECK(FPU_FLAG == cw);

    int x = -2, y = 3, w = 6, h = 10;
    CHECK(Clip_Rect(&x, &y, &w, &h, 8, 8) == 1);
    CHECK(x == 0 && y == 3 && w == 4 && h == 5);
    CHECK(Clip_Rect(&x, &y, &w, &h, 8, 8) == 0);
    x = 15;
    CHECK(Clip_Rect(&x, &y, &w, &h, 8, 8) == -1);
    CHECK(Confine_Rect(&x, &y, w, h, 8, 8) == 1 && x == 4);

    // Literals, repeat, signed 5-bit delta, 4-bit and 2-bit deltas.
    static const Byte audio[] = {0x81, 20, 30, 0xc1, 0xa2, 0x40, 0x79, 0, 0xe4};
    static const Byte samples[] = {20, 30, 30, 30, 32, 33, 32, 30, 29, 29, 30};
    static const Byte literal[] = {0x83, 'A', 'B', 'C', 0x80};
    static Byte buffer[64];
    for (int pass = 0; pass < 2; ++pass) {
        auto decode = pass ? AudioUnzap : Decompress_Frame;
        buffer[sizeof(samples)] = 0xfe;
        CHECK(decode(audio, buffer, sizeof(samples)) == sizeof(audio));
        for (unsigned i = 0; i < sizeof(samples); ++i)
            CHECK(buffer[i] == samples[i]);
        CHECK(buffer[sizeof(samples)] == 0xfe);
        auto unpack = pass ? OLD_VQA_LCW_Uncompress : VQA_LCW_Uncompress;
        CHECK(unpack(literal, buffer, sizeof(buffer)) == 3);
        CHECK(buffer[0] == 'A' && buffer[1] == 'B' && buffer[2] == 'C' && buffer[3] == 30);
    }

    // At ADPCM step 7, nibble 1 increases the prediction by one.
    alignas(4) static Byte input[32];
    static short output[32];
    static Stream state;
    static unsigned vqa_state[3];
    for (Byte &b : input)
        b = 0x11;
    for (int pass = 0; pass < 3; ++pass) {
        state.src = input + 1;
        state.dest = output;
        state.bits = 16;
        state.channels = 1;
        for (short &s : output)
            s = -1;
        if (pass == 2) {
            VQA_sosCODECInitStream(vqa_state);
            CHECK(VQA_sosCODECDecompressData(state.src, output, 16, 1, 40, vqa_state) == 40);
        } else {
            (pass ? General_sosCODECInitStream : sosCODECInitStream)(&state);
            auto decompress = pass ? General_sosCODECDecompressData : sosCODECDecompressData;
            CHECK(decompress(&state, 40) == 40);
        }
        for (int i = 0; i < 20; ++i)
            CHECK(output[i] == i + 1);
        CHECK(output[20] == -1);
    }

    static const Byte colors[] = {1, 2, 3, 4, 5, 6, 7, 8};
    static const Byte map[] = {0, 19, 0, 0xff};
    ASM_UnVQ_4x2(colors, map, buffer, 2, 1, 9);
    for (int i = 0; i < 8; ++i) {
        int pos = i + (i / 4) * 5;
        CHECK(buffer[pos] == colors[i] && buffer[pos + 4] == 19);
    }

    static const Byte intensity[] = {0, 255, 42, 255, 0};
    Word rgb[] = {0x1234, 0xffdf, 0x3141, 0xf000, 0x1234};
    Brighten_Color_565(intensity, rgb, 3, 6, 2, 2);
    CHECK(rgb[0] == 0x1234 && rgb[1] == 0xffff && rgb[2] == 0x3141);
    CHECK(rgb[3] == 0xf800 && rgb[4] == 0x1234);
    static const Word palette[] = {0, 0xf800, 0x07e0};
    static const Byte indices[] = {0, 2, 1};
    Blit blender{nullptr, palette, 0x7bef};
    ra2_msvc_blit50(&blender, rgb, indices, 3, 0, nullptr, nullptr, 0, 0);
    CHECK(rgb[0] == 0x1234 && rgb[1] == 0x7bef + 0x3e0);
    CHECK(rgb[2] == ((0x3141 >> 1) & 0x7bef) + 0x7800);

    // One column with two pixels and a one-pixel horizontal delta.
    static const int start[] = {0};
    static const Byte column[] = {0, 2, 42, 79, 2};
    Voxel v{start, nullptr, column, 0, 1, 1,
            {{4 << 8, 5 << 8, 0}, {}, {}, {1 << 8, 0, 0}}, 1, 1, 2};
    Draw_Voxel_Regular_ASM(&v);
    CHECK(VoxelDrawBuffer[5 * 256 + 4] == 42 && VoxelDrawBuffer[5 * 256 + 5] == 79);
    CHECK(v.index == 1 && VoxelPixelDeltaTable[3][0] == 768);

    // The old ripple format needs bit flags and a border around the input.
    static Point grid[25];
    DeformPoints = grid;
    DeformPointWidth = DeformPointHeight = 5;
    grid[12].height = 20;
    CHECK(ra2_legacy_ripple(2, 2, 1, 0) == 1);
    CHECK(grid[6].height == 8 && grid[6].flags == 2 && grid[0].height == 0);

    // A padded, transparent and depth-tested rectangle crossing both signed
    // 8-bit loop limits in the legacy iso renderer.
    constexpr int W = 130, H = 129, Src = W + 3, Dst = W + 1;
    static Byte pixels[H * Src], z[H * Src];
    static Word dest[H * Dst], depth[H * Dst], alpha[H * Dst];
    static Word translate[512], light[] = {0x0040, 0x0170};
    for (int i = 0; i < 512; ++i)
        translate[i] = 0x1000 + i;
    for (int i = 0; i < H * Src; ++i) {
        pixels[i] = i % 251;
        z[i] = i % 5;
    }
    for (int i = 0; i < H * Dst; ++i) {
        depth[i] = 102;
        alpha[i] = i % 2;
    }
    static IsoBlitState s;
    s.SrcPixel = pixels;
    s.SrcDepth = z;
    s.PixelTranslate = translate;
    s.AlphaPtr = alpha;
    s.DepthPtr = depth;
    s.DestPtr = dest;
    s.LightRemap = light;
    s.SpanWidth = W;
    s.SpanHeight = H;
    s.BaseDepth = 100;
    s.DepthWidth = s.AlphaWidth = Dst - W;
    s.SurfacePitch = (Dst - W) * 2;
    s.ImageRowStep = Src - W;
    Iso_Blit_Asm2(&s);
    for (int i = 0; i < H * Dst; ++i) {
        int p = (i / Dst) * Src + i % Dst;
        bool draw = i % Dst < W && pixels[p] && z[p] < 2;
        CHECK(depth[i] == (draw ? 100 + z[p] : 102));
        CHECK(dest[i] == (draw ? 0x1000 + alpha[i] * 256 + pixels[p] : 0));
    }
    CHECK(s.DestPtr == dest + H * Dst && s.DepthPtr == depth + H * Dst);
    CHECK(s.SrcPixel == pixels + H * Src && s.SrcDepth == z + H * Src);
    CHECK(s.AlphaPtr == alpha + H * Dst);
    return check_shroud();
}

extern "C" __attribute__((noreturn, force_align_arg_pointer)) void _start()
{
    int result = tests();
    asm volatile("int $0x80" :: "a"(1), "b"(result) : "memory");
    __builtin_unreachable();
}
