// SPDX-License-Identifier: GPL-3.0-or-later
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <climits>
#include <cstdlib>
#include <string_view>
#include <unordered_map>
#include <vector>
#include "localization.h"
#include "trial_font.h"
#include "../native/pixels.h"

namespace ra2::i18n {
namespace {
#include "ra2_glyphs.inc"

using View = std::string_view;
using Color = pixels::Color;

bool requested()
{
    for (auto* variable : {"RA2_LANGUAGE", "LC_ALL", "LC_MESSAGES", "LANG"}) {
        auto* raw = std::getenv(variable);
        if (!raw || !*raw) continue;
        View v(raw);
        v = v.substr(0, v.find_first_of(".@"));
        return v == "zh" || v == "zh_CN" || v == "zh-CN" || v == "zh_SG" ||
               v == "zh-SG" || v == "zh-Hans" || v == "zh_Hans";
    }
    return false;
}

const unsigned char* glyph(unsigned code, int size)
{
    auto* it = std::lower_bound(std::begin(codes), std::end(codes), code);
    if (it == std::end(codes) || *it != code) {
        if (size != 14) return nullptr;
        auto control = std::lower_bound(std::begin(control_codes), std::end(control_codes), code);
        if (control == std::end(control_codes) || *control != code) return nullptr;
        return control_mask14 + (control - control_codes) * (1 + size*size/2);
    }
    const unsigned char* data;
    switch (size) {
    case 12: data = mask12; break;
    case 14: data = mask14; break;
    case 16: data = mask16; break;
    case 22: data = mask22; break;
    case 42: data = mask42; break;
    default: return nullptr;
    }
    return data + (it - codes) * (1 + size*size/2);
}

template<typename Pixel>
void render(View text, int size, int width, Pixel put)
{
    auto* p = text.data();
    auto length = text.size();
    int pen = 0;
    while (length && pen < width) {
        auto* data = glyph(SDL_StepUTF8(&p, &length), size);
        // Only the control renderer accepts a missing character in a
        // partially covered line. Keep the surrounding text legible.
        if (!data && size == 14) data = glyph('?', size);
        if (!data) return;
        const int advance = *data++;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < advance && pen+x < width; ++x) {
                const int pos = y*size + x;
                const int alpha = (data[pos/2] >> (4*(pos%2))) & 15;
                if (alpha) put(pen+x, y, alpha);
            }
        }
        pen += advance;
    }
}

Color blend(Color bg, Color fg, int alpha)
{
    if (alpha == 15) return fg;
    const auto component = [&](unsigned mask) {
        return (((bg & mask)*(15-alpha) + (fg & mask)*alpha) / 15) & mask;
    };
    return component(0xf800) | component(0x7e0) | component(0x1f);
}
} // namespace

int game_glyph(unsigned code, unsigned char* rows)
{
    const auto* data = glyph(code, 14);
    if (!data) return 0;
    const int width = *data++;
    for (int y = 0; y < 14; ++y) {
        for (int x = 0; x < width; ++x) {
            const int pos = y*14 + x;
            const int alpha = (data[pos/2] >> (4*(pos%2))) & 15;
            if (alpha >= 6) rows[2*y + x/8] |= 0x80 >> (x%8);
        }
    }
    return width;
}

const char* font_license() { return notice; }

bool chinese()
{
    static const bool enabled = requested();
    return enabled;
}

std::string_view lookup(std::string_view key)
{
    if (!chinese()) return {};
    static const std::unordered_map<View, View> labels = {
#include "chinese.inc"
    };
    const auto it = labels.find(key);
    return it == labels.end() ? View{} : it->second;
}

// Only the small set of complete HUD formats is translated. Substrings
// inside a user-selected file or room name must not change.
std::string status(std::string_view input)
{
    if (!chinese() || input.empty() || input.size() > 512) return {};
    constexpr struct { View source, target; } messages[] = {
#include "status.inc"
    };
    for (const auto& message : messages) {
        View format = message.source, rest = input;
        std::array<View, 5> args;
        unsigned count = 0;
        while (!format.empty() && !rest.empty()) {
            const auto marker = format.front();
            format.remove_prefix(1);
            if (marker != '#' && marker != '*' && marker != '@') {
                if (rest.front() != marker) {
                    count = 0;
                    break;
                }
                rest.remove_prefix(1);
                continue;
            }
            if (count == args.size()) break;
            size_t end = rest.size();
            if (marker == '#') {
                const size_t sign = rest.front() == '-';
                end = sign;
                while (end < rest.size() && rest[end] >= '0' && rest[end] <= '9') ++end;
                if (end == sign) break;
            } else if (!format.empty()) {
                const auto suffix = format.substr(0, format.find_first_of("#*@"));
                end = rest.find(suffix);
                if (end == View::npos) break;
            }
            auto part = rest.substr(0, end);
            if (marker == '*') part = lookup(part);
            if (part.empty()) break;
            args[count++] = part;
            rest.remove_prefix(end);
        }
        if (count == 0 || !format.empty() || !rest.empty()) continue;
        std::string result;
        unsigned index = 0;
        for (auto c : message.target) {
            if (c == '#' || c == '*' || c == '@') {
                if (index >= count) return {};
                result += args[index++];
            } else result += c;
        }
        if (count == index) return result;
    }
    return {};
}

static int width_of(std::string_view text, int height, bool control = false)
{
    auto* p = text.data();
    auto length = text.size();
    int width = 0;
    bool wide = false;
    while (length) {
        const auto code = SDL_StepUTF8(&p, &length);
        const auto* data = glyph(code, height);
        wide |= code > 127 && data;
        if (control && !data && code > 127) data = glyph('?', height);
        if (!data || width > INT_MAX - *data) return -1;
        width += *data;
    }
    // Keep the existing game fonts and spacing for plain ASCII text.
    return wide ? width : -1;
}

int measure(std::string_view text, int height)
{
    return chinese() ? width_of(text, height) : -1;
}

int measure_control(std::string_view text)
{
    // A Chinese filename is still Chinese when the interface is English.
    return width_of(text, 14, true);
}

static void paint(const pixels::Canvas& canvas, int x, long long top, int size, int width, View value, Color color)
{
    if (top >= canvas.height || top + size <= 0 || x >= canvas.width || x <= -width) return;
    render(value, size, width, [&](int dx, int dy, int alpha) {
        auto px = static_cast<long long>(x) + dx;
        auto py = top + dy;
        if (px < 0 || px >= canvas.width || py < 0 || py >= canvas.height) return;
        auto& pixel = canvas.pixels[py*canvas.pitch + px];
        pixel = blend(pixel, color, alpha);
    });
}

bool draw_name(const pixels::Canvas& canvas, int x, int y, int width, View text, Color color)
{
    if (width <= 0 || measure_control(text) <= 0) return false;
    paint(canvas, x, y, 14, width, text, color);
    return true;
}

bool draw_label(const pixels::Canvas& canvas, int x, int y, const char* raw, Color color, int scale)
{
    if (!chinese() || !raw || scale <= 0) return false;
    auto value = lookup(raw);
    std::string formatted;
    if (value.empty()) {
        formatted = status(raw);
        value = formatted.empty() ? View(raw) : View(formatted);
        if (std::all_of(value.begin(), value.end(), [](unsigned char c) { return c < 128; })) return false;
    }
    const int size = scale == 1 ? 12 : scale == 2 ? 16 : scale == 3 ? 22 : 42;
    int width = measure(value, size);
    if (width < 1) return false;
    const long long top = static_cast<long long>(y) + (7LL*scale - size)/2;
    paint(canvas, x, top, size, width, value, color);
    return true;
}

bool draw(SDL_Renderer* renderer, std::string_view text, int x, int y, int width)
{
    if (width <= 0 || measure_control(text) < 0) return false;
    constexpr int size = 14;
    std::array<std::vector<SDL_FPoint>, 16> layers;
    y += (SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE - size)/2;
    render(text, size, width, [&](int dx, int dy, int alpha) {
        layers[alpha].push_back({float(x + dx), float(y + dy)});
    });
    Uint8 r, g, b, a;
    SDL_BlendMode blend;
    if (!SDL_GetRenderDrawColor(renderer, &r, &g, &b, &a) ||
        !SDL_GetRenderDrawBlendMode(renderer, &blend) ||
        !SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND)) return false;
    bool ok = true;
    for (int i = 1; i < 16 && ok; ++i) {
        auto& layer = layers[i];
        if (layer.empty()) continue;
        ok = SDL_SetRenderDrawColor(renderer, r, g, b, (a*i + 7)/15) &&
             SDL_RenderPoints(renderer, layer.data(), int(layer.size()));
    }
    SDL_SetRenderDrawColor(renderer, r, g, b, a);
    SDL_SetRenderDrawBlendMode(renderer, blend);
    return ok;
}
} // namespace ra2::i18n
