// SPDX-License-Identifier: GPL-3.0-or-later
#include "ra2_wide.h"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace
{
// VC6's wide printf uses %s for UTF-16, and %hs or %S for narrow strings.
// Parse each field here; only validated numeric fields go to snprintf.
using Text = std::vector<wchar_t>;

bool decimal(const wchar_t *&p, int &result)
{
    result = 0;
    while (*p >= '0' && *p <= '9') {
        int digit = *p++ - '0';
        if (result > (INT_MAX - digit) / 10)
            return false;
        result = result * 10 + digit;
    }
    return true;
}

struct Field {
    std::string flags;
    int width = 0;
    int precision = -1;
    enum Length { normal, short_, long_, long_long } length = normal;
    wchar_t type;

    bool parse(const wchar_t *&p, std::va_list &args)
    {
        while (*p && ra2_wcschr(L"-+ #0", *p))
            flags += static_cast<char>(*p++);
        if (*p == '*') {
            ++p;
            width = va_arg(args, int);
            if (width == INT_MIN)
                return false;
            if (width < 0) {
                width = -width;
                flags += '-';
            }
        } else if (!decimal(p, width))
            return false;

        if (*p == '.') {
            ++p;
            if (*p == '*') {
                ++p;
                precision = va_arg(args, int);
            } else if (!decimal(p, precision))
                return false;
        }
        if (*p == 'h') {
            ++p;
            length = short_;
        } else if (*p == 'l' || *p == 'w') {
            ++p;
            length = long_;
            if (*p == 'l') {
                ++p;
                length = long_long;
            }
        } else if (*p == 'I' && p[1] == '6' && p[2] == '4') {
            p += 3;
            length = long_long;
        }
        type = *p++;
        return type != 0;
    }

    bool text(Text &out, std::size_t available, std::va_list &args) const
    {
        auto start = out.size();
        bool narrow = length == short_ || (length == normal && (type == 'S' || type == 'C'));
        if (type == 'c' || type == 'C') {
            if (!available)
                return false;
            int c = va_arg(args, int);
            out.push_back(static_cast<wchar_t>(narrow ? c & 0xff : c));
        } else if (narrow) {
            auto *value = va_arg(args, const char *);
            if (!value)
                value = "(null)";
            // UTF-16 output never needs more units than the UTF-8 byte count.
            auto bytes = precision >= 0 ? strnlen(value, precision) : std::strlen(value);
            out.resize(start + bytes);
            if (bytes) {
                auto n = ra2_mbstowcs(out.data() + start, value, bytes);
                if (n == SIZE_MAX || n > available)
                    return false;
                out.resize(start + n);
            }
        } else {
            auto *value = va_arg(args, const wchar_t *);
            if (!value)
                value = L"(null)";
            std::size_t n = 0;
            while ((precision < 0 || n < static_cast<unsigned>(precision)) && value[n]) {
                if (++n > available)
                    return false;
            }
            out.insert(out.end(), value, value + n);
        }
        auto size = out.size() - start;
        if (size < static_cast<unsigned>(width)) {
            bool left = flags.find('-') != std::string::npos;
            out.insert(left ? out.end() : out.begin() + start, width - size, L' ');
        }
        return true;
    }

    template <typename Number>
    bool numeric(Text &out, std::size_t available, const char *modifier, Number value) const
    {
        std::string format = "%" + flags;
        if (width)
            format += std::to_string(width);
        if (precision >= 0)
            format += "." + std::to_string(precision);
        format += modifier;
        format += static_cast<char>(type);

        char local[96];
        int n = std::snprintf(local, sizeof local, format.c_str(), value);
        if (n < 0 || static_cast<unsigned>(n) > available)
            return false;
        if (static_cast<unsigned>(n) < sizeof local)
            out.insert(out.end(), local, local + n);
        else {
            std::vector<char> full(std::size_t(n) + 1);
            if (std::snprintf(full.data(), full.size(), format.c_str(), value) != n)
                return false;
            out.insert(out.end(), full.begin(), full.end() - 1);
        }
        return true;
    }

    bool append(Text &out, std::size_t available, std::va_list &args) const
    {
        if (static_cast<unsigned>(width) > available)
            return false;
        if (ra2_wcschr(L"sScC", type))
            return text(out, available, args);
        if (precision >= 0 && static_cast<unsigned>(precision) > available)
            return false;
        if (ra2_wcschr(L"di", type)) {
            long long value;
            if (length == long_long)
                value = va_arg(args, long long);
            else if (length == long_)
                value = static_cast<std::int32_t>(va_arg(args, long));
            else {
                value = va_arg(args, int);
                if (length == short_)
                    value = static_cast<short>(value);
            }
            return numeric(out, available, "ll", value);
        }
        if (ra2_wcschr(L"ouxX", type)) {
            unsigned long long value;
            if (length == long_long)
                value = va_arg(args, unsigned long long);
            else if (length == long_)
                value = static_cast<std::uint32_t>(va_arg(args, unsigned long));
            else {
                value = va_arg(args, unsigned);
                if (length == short_)
                    value = static_cast<unsigned short>(value);
            }
            return numeric(out, available, "ll", value);
        }
        if (ra2_wcschr(L"feEgGF", type))
            return numeric(out, available, "", va_arg(args, double));
        return false;
    }
};

bool build(Text &out, std::size_t limit, const wchar_t *p, std::va_list &args)
{
    while (*p) {
        if (*p == '%' && p[1] != '%') {
            ++p;
            Field field;
            if (!field.parse(p, args) || !field.append(out, limit - out.size(), args))
                return false;
        } else {
            if (out.size() >= limit)
                return false;
            if (*p == '%')
                ++p;
            out.push_back(*p++);
        }
    }
    return true;
}
} // namespace

int ra2_vswprintf(wchar_t *dest, std::size_t capacity, const wchar_t *format, std::va_list args)
{
    if (!dest || !capacity || !format) {
        errno = EINVAL;
        return -1;
    }
    // Int_To_WideString_Width in src/wstring.cpp reuses its format buffer as
    // the output buffer. Finish reading all arguments before writing anything.
    std::va_list copy;
    va_copy(copy, args);
    Text out;
    bool ok = build(out, std::min<std::size_t>(capacity - 1, INT_MAX), format, copy);
    va_end(copy);
    if (!ok) {
        dest[0] = 0;
        errno = EINVAL;
        return -1;
    }
    std::copy(out.begin(), out.end(), dest);
    dest[out.size()] = 0;
    return static_cast<int>(out.size());
}

int ra2_swprintf(wchar_t *dest, std::size_t capacity, const wchar_t *format, ...)
{
    std::va_list args;
    va_start(args, format);
    int result = ra2_vswprintf(dest, capacity, format, args);
    va_end(args);
    return result;
}
