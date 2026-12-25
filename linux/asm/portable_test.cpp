// SPDX-License-Identifier: GPL-3.0-or-later
// The C++ library uses the same declarations and data layouts as the staged game.
#include "always.h"
#include "rect.h"
#include "voxlib.h"
#include "vqalib/cmp.h"
#include "vqalib/unvq.h"
#include "iso_state.h"
#include "shroud.h"
#include <cstdint>
#include <cstdio>
#include <cstring>

using Byte = unsigned char;
using Word = unsigned short;
extern "C" {
int FPU_FLAG;
Word *HicolorTable;
Byte PaletteInterpolationTable[256][256];
short VoxelPixelDeltaTable[VOXEL_BITMAP_WIDTH][2];
Byte VoxelNormalTranslateTable[VOXEL_PALETTE_SIZE];
Byte VoxelDrawBuffer[VOXEL_BITMAP_WIDTH * VOXEL_BITMAP_HEIGHT];
Byte VoxelPaletteTranslateTable[MAX_PALETTE_LOOKUP_ENTRIES][VOXEL_PALETTE_SIZE];

extern float sin_tab[];
bool Detect_MMX_Availability();
bool Detect_CMOV_Availability();
void Iso_Blit_Asm2(IsoBlitState *);
void Adjust_Color_565(void *, void *, int, int, int, int, bool *);
void Brighten_Color_565(Byte *, Word *, int, int, int, int);
void Asm_Interpolate_Line_Interpolate(Byte *, Byte *, int, int, int);
void Draw_Voxel_Regular_ASM(VoxelFuncArgumentStruct *);
void Draw_Voxel_Reverse_ASM(VoxelFuncArgumentStruct *);
void Draw_Voxel_Regular_Normals_ASM(VoxelFuncArgumentStruct *);
void Draw_Voxel_Reverse_Normals_ASM(VoxelFuncArgumentStruct *);
void Draw_Voxel_Regular_Lighting_Normals_ASM(VoxelFuncArgumentStruct *);
void Draw_Voxel_Reverse_Lighting_Normals_ASM(VoxelFuncArgumentStruct *);
}

#define REQUIRE(test) do { if (!(test)) { \
    std::fprintf(stderr, "%s:%d: %s failed\n", __FILE__, __LINE__, #test); \
    return false; \
} } while (false)

static bool tiles()
{
    constexpr int w = 130, h = 129, stride = w + 1, size = stride * h;
    static Byte image[size], z[size];
    static Word dest[size], depth[size], alpha[size], translate[512], light[] = {0x40, 0x170};
    for (int i = 0; i < size; ++i) {
        image[i] = i % 251;
        z[i] = i % 5;
        alpha[i] = i % 2;
        depth[i] = 102;
    }
    for (int i = 0; i < 512; ++i)
        translate[i] = 0x1000 + i;

    IsoBlitState s{};
    s.SrcPixel = image;
    s.SrcDepth = z;
    s.DestPtr = dest;
    s.DepthPtr = depth;
    s.AlphaPtr = alpha;
    s.PixelTranslate = translate;
    s.LightRemap = light;
    s.BaseDepth = 100;
    s.SpanWidth = w;
    s.SpanHeight = h;
    s.ImageRowStep = s.AlphaWidth = s.DepthWidth = 1;
    s.SurfacePitch = 2;
    Iso_Blit_Asm2(&s);
    for (int i = 0; i < size; ++i) {
        const bool paint = i % stride < w && image[i] && z[i] < 2;
        REQUIRE(dest[i] == (paint ? 0x1000 + alpha[i] * 256 + image[i] : 0));
        REQUIRE(depth[i] == (paint ? 100 + z[i] : 102));
    }
    REQUIRE(s.DestPtr == dest + size && s.DepthPtr == depth + size && s.AlphaPtr == alpha + size);
    REQUIRE(s.SrcPixel == image + size && s.SrcDepth == z + size);
    return true;
}

static bool shroud()
{
    struct Position { int X, Y; };
    struct Box { int X, Y, Width, Height; };
    struct Ring {
        Word pixels[8];
        unsigned Get_Buffer_Width() const { return 4; }
        std::uintptr_t Get_Buffer_Offset(Position p) {
            return reinterpret_cast<std::uintptr_t>(pixels + (6 + p.X + p.Y * 4) % 8);
        }
        std::uintptr_t Wrap_Overflow(std::uintptr_t p) {
            return p < reinterpret_cast<std::uintptr_t>(pixels + 8) ? p : p - sizeof(pixels);
        }
    } ring{};
    const Byte shape[] = {1, 0xff, 0xfe, 4, 5, 6, 7, 8};
    ra2::raster::draw_shroud(ring, 20, Position{0, 20}, Box{1, 20, 3, 2}, Box{0, 0, 4, 2}, shape);
    const Word expected[] = {0, 4, 0, 6, 7, 8, 0, 255};
    REQUIRE(!std::memcmp(ring.pixels, expected, sizeof(expected)));
    return true;
}

static bool voxels()
{
    // Four columns, two empty. The file offsets are little-endian and may
    // start between words. Each nonempty column has two separated runs.
    alignas(4) Byte start[] = {0, 2,1,0,0, 255,255,255,255, 255,255,255,255, 2,1,0,0};
    alignas(4) Byte end[] = {0, 10,1,0,0, 255,255,255,255, 255,255,255,255, 10,1,0,0};
    const Byte plain[] = {1,2,42,79,2, 1,1,12,1};
    const Byte normals[] = {1,2,42,1,79,2,2, 1,1,12,3,1};
    Byte data[0x102 + sizeof(normals)] = {};
    VoxelNormalTranslateTable[1] = 9;
    VoxelNormalTranslateTable[2] = 3;
    VoxelNormalTranslateTable[3] = 6;
    VoxelPaletteTranslateTable[9][42] = 29;
    VoxelPaletteTranslateTable[3][79] = 19;
    VoxelPaletteTranslateTable[6][12] = 17;

    void (*draw[])(VoxelFuncArgumentStruct *) = {
        Draw_Voxel_Regular_ASM, Draw_Voxel_Reverse_ASM,
        Draw_Voxel_Regular_Normals_ASM, Draw_Voxel_Reverse_Normals_ASM,
        Draw_Voxel_Regular_Lighting_Normals_ASM, Draw_Voxel_Reverse_Lighting_Normals_ASM
    };
    for (int mode = 0; mode < 6; ++mode) {
        const bool reverse = mode & 1, lit = mode >= 4;
        const unsigned size = mode < 2 ? sizeof(plain) : sizeof(normals);
        std::memcpy(data + 0x102, mode < 2 ? plain : normals, size);
        end[1] = end[13] = 2 + size - 1;
        VoxelFuncArgumentStruct s{start + 1, end + 1, data, 3, -1, -2,
            {{3 << 8, 5 << 8, 0}, {256, 0, 0}, {0, 256, 0}, {256, 0, 0}}, 2, 2, 5};
        static Byte expected[sizeof(VoxelDrawBuffer)];
        std::memset(expected, 0xab, sizeof(expected));
        std::memset(VoxelDrawBuffer, 0xab, sizeof(expected));
        const int origins[] = {5 * 256 + 3, 6 * 256 + 4};
        for (int p : origins) {
            expected[p + (reverse ? 3 : 1)] = lit ? 29 : 42;
            expected[p + 2] = lit ? 19 : 79;
            expected[p + (reverse ? 0 : 4)] = lit ? 17 : 12;
        }
        draw[mode](&s);
        REQUIRE(!std::memcmp(VoxelDrawBuffer, expected, sizeof(expected)));
        REQUIRE(s.StartIndex == -1 && VoxelPixelDeltaTable[4][0] == 1024);
        REQUIRE(s.TransformMatrix[0].I == 4 << 8 && s.TransformMatrix[0].J == 6 << 8);
    }
    return true;
}

static bool palette()
{
    // Exercise the real in-memory channel order, including every color the
    // RGB565 renderer can present. Index zero always stays transparent.
    static_assert(sizeof(RGBClass) == 3);
    RGBClass colors[256];
    Word packed[256];
    bool tint[256] = {};
    colors[0] = RGBClass(255, 255, 255);
    for (unsigned base = 0; base < 65536; base += 255) {
        for (int i = 1; i < 256; ++i) {
            const Word c = base + i - 1;
            colors[i] = RGBClass((c >> 11) << 3, ((c >> 5) & 63) << 2, (c & 31) << 3);
        }
        Adjust_Color_565(colors, packed, 65536, 65536, 65536, 65536, tint);
        REQUIRE(packed[0] == 0);
        for (int i = 1; i < 256; ++i)
            REQUIRE(packed[i] == static_cast<Word>(base + i - 1));
    }
    colors[1] = colors[2] = colors[0];
    tint[1] = true;
    Adjust_Color_565(colors, packed, 65536, 32768, 0, 16384, tint);
    REQUIRE(packed[1] == 0xfbe0 && packed[2] == 0x39e7);
    return true;
}

static bool pixels()
{
    Byte mask[] = {0, 255, 42, 255, 0};
    Word rgb[] = {0x1234, 0xffdf, 0x3141, 0xf000, 0x1234};
    Brighten_Color_565(mask, rgb, 3, 6, 2, 2);
    REQUIRE(rgb[0] == 0x1234 && rgb[1] == 0xffff && rgb[2] == 0x3141);
    REQUIRE(rgb[3] == 0xf800 && rgb[4] == 0x1234);

    Byte src[] = {1, 2, 3, 4}, dst[16] = {};
    PaletteInterpolationTable[2][1] = 5;
    PaletteInterpolationTable[4][3] = 6;
    PaletteInterpolationTable[6][5] = 7;
    Asm_Interpolate_Line_Interpolate(src, dst, 2, 2, 8);
    REQUIRE(dst[1] == 5 && dst[5] == 7 && dst[9] == 6 && dst[11] == 0);
    return true;
}

static bool video()
{
    Byte book[] = {1, 2, 3, 4, 5, 6, 7, 8}, blocks[] = {0, 19, 0, 0xff}, pixels[18] = {};
    ASM_UnVQ_4x2(book, blocks, pixels, 2, 1, 9);
    for (int i = 0; i < 8; ++i) {
        const int offset = i + 5 * (i / 4);
        REQUIRE(pixels[offset] == book[i] && pixels[offset + 4] == 19);
    }
    Word colors[] = {0, 0x2468}, frame[16] = {};
    Byte solid[] = {1, 0x80};
    HicolorTable = colors;
    ASM_UnVQ1_C1_TABLE_ALT(book, solid, reinterpret_cast<Byte *>(frame), 1, 1, 4);
    for (int i = 0; i < 16; ++i)
        REQUIRE(frame[i] == (i & 4 ? 0 : 0x2468));
    HicolorTable = nullptr;

    const char input[] = "\x83" "ABC" "\x10\x03\xfe\x04\x00!\x80";
    char out[12] = {};
    REQUIRE(VQA_LCW_Uncompress(input, out, sizeof(out)) == 11);
    REQUIRE(!std::memcmp(out, "ABCABCA!!!!", sizeof(out)));
    return true;
}

static bool audio()
{
    Byte data[] = {0x81, 20, 30, 0xc1, 0xa2, 0x40, 0x79, 0, 0xe4};
    const Byte samples[] = {20, 30, 30, 30, 32, 33, 32, 30, 29, 29, 30};
    Byte out[sizeof(samples)] = {};
    REQUIRE(AudioUnzap(data, out, sizeof(out)) == sizeof(data));
    REQUIRE(!std::memcmp(out, samples, sizeof(out)));

    Byte stereo[] = {0x11, 0x11, 0x99, 0x99};
    short pcm[8];
    VQASOS state{};
    VQA_sosCODECInitStream(&state);
    for (int pass = 0; pass < 2; ++pass) {
        VQA_sosCODECDecompressData(stereo, pcm, 16, 2, sizeof(pcm), &state);
        for (int i = 0; i < 4; ++i) {
            const int value = pass * 4 + i + 1;
            REQUIRE(pcm[2 * i] == value && pcm[2 * i + 1] == -value);
        }
    }
    return true;
}

int main()
{
    unsigned bits;
    std::memcpy(&bits, &sin_tab[1], sizeof(bits));
    return bits == 0x3a490fd9 && !Detect_MMX_Availability() && !Detect_CMOV_Availability() &&
           tiles() && shroud() && voxels() && palette() && pixels() && video() && audio() ? 0 : 1;
}
