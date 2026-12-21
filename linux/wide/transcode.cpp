// SPDX-License-Identifier: GPL-3.0-or-later
#include "ra2_wide.h"
#include "utf8.h"
#include "utf16.h"

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace
{
using Code = std::uint32_t;

using ra2::unicode::decode;
using ra2::unicode::encode;

unsigned encode(Code value, char *out)
{
    if (value < 0x80) {
        out[0] = static_cast<char>(value);
        return 1;
    }
    const unsigned n = value < 0x800 ? 2 : value < 0x10000 ? 3 : 4;
    for (unsigned i = n - 1; i; --i) {
        out[i] = static_cast<char>(0x80 | (value & 0x3f));
        value >>= 6;
    }
    out[0] = static_cast<char>((n == 2 ? 0xc0 : n == 3 ? 0xe0 : 0xf0) | value);
    return n;
}

// A count of SIZE_MAX denotes a C string. C conversions stop at the output
// limit and exclude the terminator from their return value. Explicit lengths
// instead process every unit, including any embedded NUL.
template <typename In, typename Out>
std::size_t convert(const In *input, std::size_t count, Out *output, std::size_t capacity)
{
    const bool c_string = count == SIZE_MAX;
    std::size_t written = 0;
    while (count && written < capacity) {
        if (c_string && !*input) {
            if (output)
                output[written] = 0;
            break;
        }
        Code value;
        unsigned consumed = decode(input, count, value);
        if (!consumed) {
            errno = EILSEQ;
            return SIZE_MAX;
        }
        Out units[4];
        unsigned n = encode(value, units);
        if (n > capacity - written)
            break;
        if (output)
            std::memcpy(output + written, units, n * sizeof(Out));
        written += n;
        input += consumed;
        count -= consumed;
    }
    return written;
}

template <typename In, typename Out>
int convert_win(const In *input, int count, Out *output, int capacity)
{
    if (!input || count < -1 || count == 0 || capacity < 0 || (capacity && !output) ||
        (capacity && static_cast<const void *>(input) == static_cast<const void *>(output))) {
        errno = EINVAL;
        return 0;
    }
    std::size_t units = count;
    if (count == -1) {
        units = 1;
        while (input[units - 1])
            ++units;
    }
    // Limit the first pass even on i386, where encoding could expand beyond
    // SIZE_MAX. Leave output intact on errors or insufficient capacity.
    auto n = convert(input, units, static_cast<Out *>(nullptr), std::size_t(INT_MAX) + 4);
    if (n == SIZE_MAX)
        return 0;
    if (n > INT_MAX || (capacity && n > static_cast<unsigned>(capacity))) {
        errno = ERANGE;
        return 0;
    }
    if (capacity)
        convert(input, units, output, n);
    return static_cast<int>(n);
}
} // namespace

int ra2_mb_to_wide(const char *s, int n, wchar_t *out, int capacity)
{
    return convert_win(s, n, out, capacity);
}

int ra2_wide_to_mb(const wchar_t *s, int n, char *out, int capacity)
{
    return convert_win(s, n, out, capacity);
}

std::size_t ra2_mbstowcs(wchar_t *out, const char *s, std::size_t capacity)
{
    return convert(s, SIZE_MAX, out, out ? capacity : SIZE_MAX);
}

std::size_t ra2_wcstombs(char *out, const wchar_t *s, std::size_t capacity)
{
    return convert(s, SIZE_MAX, out, out ? capacity : SIZE_MAX);
}

int ra2_putws(const wchar_t *text)
{
    auto n = ra2_wcstombs(nullptr, text, 0);
    if (n == SIZE_MAX)
        return EOF;
    std::vector<char> line(n + 1);
    ra2_wcstombs(line.data(), text, n + 1);
    return std::puts(line.data());
}
