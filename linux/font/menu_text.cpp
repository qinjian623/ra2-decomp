// SPDX-License-Identifier: GPL-3.0-or-later
#include "menu_text.h"
#include "localization.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <climits>
#include <cstdlib>
#include <map>
#include <vector>
#include "always.h"
#include "window.h"
#include "bsurface.h"
#include "csf.h"
#include "ra2_wide.h"
#include "scoped_text.h"
#include "stringtable.h"

int Is_String_Table_Loaded(); // StringTable::IsLoaded

namespace ra2::game {
struct MenuText::Impl final : window::ControlFont {
    ScopedText text;
    window::ControlFont* previous = nullptr;
    bool installed = false, localized = false, own_strings = false;
    std::map<std::string, std::string> labels;
    std::vector<wchar_t> line;
    std::vector<unsigned short> mask;
    std::vector<SDL_FRect> pixels;
    std::string current, preview;
    int width = -1;
    bool use_system = false;

    const Source source;
    bool prefer_chinese = false;

    explicit Impl(Source source) : source(source)
    {
        if (!text.loaded() && !i18n::chinese()) return;
        const char* language = std::getenv("RA2_LANGUAGE");
        prefer_chinese = source == Source::game && i18n::chinese() && language && std::string_view(language) == "zh";
        localized = Is_String_Table_Loaded() != 0;
        if (!localized) localized = own_strings = StringTable::LoadFile("RA2MD.str") != 0;
        previous = window::set_control_font(this);
        installed = true;
    }

    ~Impl()
    {
        if (installed) window::set_control_font(previous);
        if (own_strings) StringTable::Unload();
    }

    std::string_view game_label(const std::string& key)
    {
        if (!localized || key.size() >= sizeof(CSFLabel::Name)) return {};
        auto [item, fresh] = labels.try_emplace(key);
        if (fresh) {
            auto* value = StringTable::FindString(key.c_str());
            if (!value || !*value) return {};
            int bytes = ra2_wide_to_mb(value, -1, nullptr, 0);
            if (bytes <= 1) return {};
            auto& result = item->second;
            result.resize(bytes);
            ra2_wide_to_mb(value, -1, result.data(), bytes);
            result.pop_back();
            // Only an explicit Chinese menu overrides English GUI captions.
            // Leave the CSF itself untouched, including map and mission titles.
            if (prefer_chinese && std::all_of(result.begin(), result.end(), [](unsigned char c) { return c < 128; })) {
                if (auto label = i18n::lookup(key); !label.empty()) result = label;
            }
            for (auto p = value; *p; ++p) {
                if (*p > 127 && (!text.loaded() || !BitFont::Instance->GetCharacterBitmap(*p))) {
                    if (i18n::measure_control(result) < 0) result.clear();
                    break;
                }
            }
        }
        return item->second;
    }

    std::string_view translate(const std::string& key) override
    {
        if (key.compare(0, 4, "GUI:") == 0) {
            const auto value = game_label(key);
            if (!value.empty()) return value;
        }
        if (key.compare(0, 7, "Playing") == 0) {
            preview = i18n::status(key);
            if (i18n::measure(preview) >= 0) return preview;
        }
        return i18n::lookup(key);
    }

    // The window API supplies UTF-8, while BitText takes UTF-16. Keep one
    // converted line for the consecutive measure + paint calls in draw.cpp.
    int measure(std::string_view value) override
    {
        if (!text.loaded()) return i18n::measure_control(value);
        if (value == current) return width;
        current = value;
        width = -1;
        use_system = false;
        line.resize(value.size() + 1);
        const int n = ra2_mb_to_wide(value.data(), value.size(), line.data(), value.size());
        if (!n) return -1;
        line.resize(n + 1);
        line[n] = 0;
        auto* font = BitFont::Instance;
        int size = 0;
        bool missing_ascii = false, wide = false, missing_wide = false;
        for (int i = 0; i < n; ++i) {
            const auto ch = line[i];
            if (ch > 127) wide = true;
            auto* glyph = font->GetCharacterBitmap(ch);
            if (glyph) size += *glyph + font->Spacing;
            else if (ch < 128) {
                missing_ascii = true;
                size += SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
            } else {
                missing_wide = true;
                if (font->MissingChar)
                    size += *static_cast<unsigned char*>(font->MissingChar) + font->Spacing;
            }
        }
        // The generated BitFont is a monochrome copy of the control font.
        // Its extra advance would clip long save descriptions in dialogs.
        if (missing_wide || (wide && source == Source::trial)) {
            int replacement = i18n::measure_control(value);
            if (replacement > 0) {
                use_system = true;
                return width = replacement;
            }
        }
        // Keep unlocalized controls readable with a partial font.
        if (missing_ascii && !wide) return -1;
        return width = size;
    }

    bool uses_fallback(std::string_view value) override
    {
        if (!text.loaded()) return true;
        return measure(value) < 0 || use_system;
    }

    bool draw(SDL_Renderer* renderer, std::string_view value, int x, int y, int space) override
    {
        if (!text.loaded()) return i18n::draw(renderer, value, x, y, space);
        int w = std::min(space, measure(value));
        if (use_system) return i18n::draw(renderer, value, x, y, space);
        auto* font = BitFont::Instance;
        int h = font->InternalPTR->FontHeight;
        if (w < 1 || h < 1 || h > INT_MAX / 2 / w || font->pGraphBuffer) return false;
        mask.assign(w * h, 0);
        BSurface buffer(w, h, 2, mask.data());
        const auto bounds = font->Bounds;
        const auto origin = font->TabOrigin;
        const auto color = font->SetColor(0xffff);
        const bool clip = font->SetClipMode(true);
        font->SetBounds(nullptr);

        // Keep ASCII extensions in mixed filenames even with a font subset.
        auto fallback = [&](wchar_t c) { return c < 128 && !font->GetCharacterBitmap(c); };
        int pen = 0;
        for (int start = 0; line[start] && pen < w;) {
            bool debug = fallback(line[start]);
            int end = start + 1;
            while (line[end] && fallback(line[end]) == debug) ++end;
            if (debug) {
                std::string narrow(line.begin() + start, line.begin() + end);
                SDL_RenderDebugText(renderer, x + pen, y, narrow.c_str());
                pen += int(narrow.size()) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE;
            } else {
                pen = BitText::Instance->Print(font, &buffer, line.data() + start, pen, 0, end - start, 0);
            }
            start = end;
        }
        font->SetClipMode(clip);
        font->Bounds = bounds;
        font->Set_Tab_Origin(origin);
        font->SetColor(color);

        // SDL already has the control's foreground colour and clip rectangle.
        // Submit horizontal runs from the engine's one-colour bitmap together.
        pixels.clear();
        y += (SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE - h) / 2;
        for (int row = 0; row < h; ++row) {
            auto* data = mask.data() + row * w;
            for (int col = 0; col < w;) {
                if (!data[col]) { ++col; continue; }
                int first = col++;
                while (col < w && data[col]) ++col;
                pixels.push_back({float(x + first), float(y + row), float(col - first), 1});
            }
        }
        return pixels.empty() || SDL_RenderFillRects(renderer, pixels.data(), int(pixels.size()));
    }
};

MenuText::MenuText(Source source) : impl(std::make_unique<Impl>(source)) {}
MenuText::~MenuText() = default;
bool MenuText::loaded() const { return impl->text.loaded(); }
} // namespace ra2::game
