// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"
#include "audsrc.h"
#include "ramfile.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(expr)                                                                                     \
    do {                                                                                                \
        if (!(expr)) {                                                                                  \
            std::fprintf(stderr, "WAV fmt size %d, line %d: %s\n", fmt_size, __LINE__, #expr);          \
            std::abort();                                                                               \
        }                                                                                               \
    } while (false)

namespace
{
// Write the little-endian RIFF fields individually, independent of C++ struct padding.
void check_wave(int bits, int channels, int fmt_size, bool metadata = false)
{
    const bool ima = bits == 4;
    const int rate = ima ? 8000 : 22050;
    const int block = ima ? 256 : channels * bits / 8;
    const int block_samples = ima ? 1 + 2 * (block - 4 * channels) / channels : 0;
    // With metadata, include a short final IMA block (one predictor and
    // four bytes per channel), or the optional final pad for odd mono PCM.
    const int length = ima ? block + (metadata ? 8 * channels : 0) : (bits == 8 ? 15 : 16);
    const int pad = metadata ? length & 1 : 0;
    const int data_start = 12 + 8 + fmt_size + (fmt_size & 1) + (ima ? 12 : 0) + (metadata ? 14 : 0) + 8;
    unsigned char buffer[384]{};
    RAMFileClass file(buffer, sizeof buffer);
    CHECK(file.Open(FileClass::WRITE));
    auto write = [&](const void* p, int n) { CHECK(file.Write(p, n) == n); };
    auto word = [&](std::uint16_t n) { write(&n, 2); };
    auto dword = [&](std::uint32_t n) { write(&n, 4); };

    write("RIFF", 4);
    dword(data_start + length + pad - 8);
    write("WAVEfmt ", 8);
    dword(fmt_size);
    word(ima ? 0x11 : 1);
    word(channels);
    dword(rate);
    dword(ima ? rate * block / block_samples : rate * block);
    word(block);
    word(bits);
    if (fmt_size >= 18) word(fmt_size - 18);
    if (ima && fmt_size >= 20) word(block_samples);
    if (fmt_size & 1) word(0x005a); // One extra fmt byte and its pad.
    if (ima) {
        write("fact", 4);
        dword(4);
        dword(block_samples + (metadata ? 9 : 0));
    }
    if (metadata) {
        write("JUNK", 4);
        dword(5);
        write("abcde", 6); // Five bytes followed by one RIFF pad byte.
    }
    write("data", 4);
    dword(length);
    unsigned char payload[272] = {0x34, 0x12};
    write(payload, length);
    if (pad) write("\0", 1);
    file.Close();

    CHECK(file.Open(FileClass::READ));
    CHECK(file.Seek(7, SEEK_SET) == 7); // The reader must rewind to the RIFF header.
    AudioFormat format;
    AudioFormatInit(&format);
    format.BlockSize = 123; // A previous compressed stream may have left a block size.
    int bytes = 0;
    CHECK(AudioFormatReadWaveFile(&file, &format, &bytes) == 1);
    CHECK(format.Rate == rate && format.Channels == channels);
    CHECK(format.Flags == mAUDIO_FORMAT_PCM && format.SampleWidth == (bits == 8 ? 1 : 2));
    CHECK(format.Compression == (ima ? AUDIO_COMPRESS_IMA_ADPCM : AUDIO_COMPRESS_NONE));
    CHECK(format.BlockSize == (ima ? block : 0));
    // AudioFormatUpdate uses four bits per sample for the IMA byte rate.
    CHECK(format.BytesPerSecond == (ima ? 4000 * channels : rate * block));
    CHECK(file.Is_Open() && bytes == length && file.Seek(0, SEEK_CUR) == data_start);
    unsigned char actual[sizeof payload];
    CHECK(file.Read(actual, bytes) == bytes && !std::memcmp(actual, payload, bytes));
    CHECK(file.Seek(0, SEEK_CUR) + pad == file.Size());
    if (bits == 16 && channels == 2) {
        // A 20-second stereo music buffer overflows a 32-bit intermediate
        // when the source rate is 44.1 kHz and time is in milliseconds.
        format.Rate = 44100;
        AudioFormatUpdate(&format);
        CHECK(AudioFormatBytes(&format, SECONDS(20)) == 3528000);
    }

    CHECK(AudioFormatReadWaveFile(&file, &format, nullptr) == 1);
    CHECK(file.Seek(0, SEEK_CUR) == data_start);
    // Change one field in the same memory file, then restore it for the
    // next case. Even a 32-bit length must not cause a large allocation.
    auto reject = [&](int offset, std::uint32_t value, int width = 4) {
        std::uint32_t original = 0;
        std::memcpy(&original, buffer + offset, width);
        std::memcpy(buffer + offset, &value, width);
        bytes = 42;
        CHECK(!AudioFormatReadWaveFile(&file, &format, &bytes));
        CHECK(file.Is_Open() && bytes == 0);
        std::memcpy(buffer + offset, &original, width);
    };
    reject(4, 3);                       // No room for WAVE.
    reject(4, data_start + length - 9); // Last sample falls outside RIFF.
    reject(4, file.Size() - 7);         // RIFF exceeds the physical file.
    reject(4, 0xffffffffu);
    reject(12, 0x4b4e554a); // JUNK instead of fmt.
    reject(16, 15);
    reject(16, 17);         // Incomplete cbSize.
    reject(16, 0xffffffffu);
    reject(20, 3, 2);       // Unsupported encoding.
    reject(22, 0, 2);
    reject(22, 3, 2);
    reject(24, 0);
    reject(24, 0xffffffffu);
    reject(32, 0, 2);
    reject(32, block + 1, 2);
    reject(34, 12, 2);
    if (fmt_size >= 18) reject(36, fmt_size - 17, 2); // Extension exceeds fmt.
    if (ima && fmt_size >= 20) {
        reject(36, 1, 2); // Half a samples-per-block word.
        reject(38, block_samples + 1, 2);
    }
    if (metadata) {
        reject(data_start - 18, 4); // Next header would start two bytes too early.
        reject(data_start - 18, 0xffffffffu);
    }
    reject(data_start - 4, 0);
    reject(data_start - 4, 0xffffffffu);
    if (block > 1) reject(data_start - 4, length - 1); // Incomplete frame or IMA group.
    CHECK(AudioFormatReadWaveFile(&file, &format, &bytes) == 1 && bytes == length);
}
} // namespace

int main()
{
    check_wave(16, 2, 16); // PCM
    check_wave(16, 2, 18); // PCM with zero extension length
    check_wave(16, 2, 16, true);
    check_wave(8, 1, 16);  // Terminal odd data without padding
    check_wave(8, 1, 19, true);
    check_wave(4, 1, 20);  // IMA ADPCM with samples per block and a fact chunk
    check_wave(4, 1, 20, true);
    check_wave(4, 2, 21, true);
}
