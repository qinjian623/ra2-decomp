// SPDX-License-Identifier: GPL-3.0-or-later
#include "image_view.h"
#include "interface_art.h"
#include "pcx_image.h"
#include "shp_frame.h"
#include "file_path.h"
#include "mix.h"
#include "input_events.h"
#include "screen.h"
#include "keyboard.h"
#include "_surface.h"
#include "dsurface.h"
#include "../map/objects/sprite.h"
#include <SDL3/SDL.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <strings.h>
#include <utility>
#include <vector>

extern KeyboardClass* Keyboard;

namespace ra2::game {
namespace {
using namespace pixels;
namespace fs = std::filesystem;

const TheaterDataType* sprite_theater(const fs::path& file)
{
    const auto ext = file.extension();
    if (ext.empty()) return nullptr;
    for (const auto& info : Theaters)
        if (!strcasecmp(ext.c_str()+1, info.Suffix)) return &info;
    return nullptr;
}

bool check_sheet(const char* name)
{
    // TMP starts with the nonzero tile width, SHP with two zero flag bytes.
    // Don't load a directory of terrain tiles to look for a few sprites.
    {
        CCFileClass file(name);
        unsigned short flags = 0;
        if (!file.Is_Available() || file.Read(&flags, sizeof(flags)) != sizeof(flags) || flags)
            return false;
    }
    objects::Sprite sheet;
    if (!sheet.read(name)) return false;
    const auto& header = *sheet.shape();
    if (header.Width > 4096 || header.Height > 4096) return false;
    // The viewer can step through every frame. Validate crops, offsets and
    // compressed lines without allocating an entire canvas for each frame.
    const auto* frames = reinterpret_cast<const SHPFrame*>(sheet.data.data() + sizeof(SHPStruct));
    bool visible = false;
    for (int i = 0; i < header.Count; ++i) {
        const auto& f = frames[i];
        if (!f.Width && !f.Height && f.Left >= 0 && f.Top >= 0 &&
            f.Left <= header.Width && f.Top <= header.Height) continue;
        if (!sheet.check(i)) return false;
        visible = true;
    }
    return visible;
}

Bytes read_image_file(const std::string& path, int limit)
{
    // A path chosen in the file picker must not silently open a different
    // resource of the same name in the game's active archives.
    const auto colon = path.find(':');
    if (colon != path.npos && !fs::is_regular_file(path)) {
        const auto outer = files::selected_spelling(path.substr(0,colon));
        return read_mix_asset(outer + path.substr(colon),limit);
    }
    if (fs::path(path).has_parent_path()) {
        files::FileAlias selected(fs::absolute(path).lexically_normal().c_str());
        return read_resource(selected.name(),limit);
    }
    if (path.size() >= _MAX_PATH) throw std::invalid_argument("image name too long");
    return read_resource(path.c_str(),limit);
}

struct Palette {
    std::string name;
    std::array<Color,256> rgb;
};

struct Picture {
    Bytes data;
    IndexedFrame sprite{}, shadow{};
    PcxImage pcx;
    std::vector<Palette> palettes;
    std::string name;
    unsigned frame = 0, selected = 0;
    bool indexed = false;

    void add_palette(const std::string& path)
    {
        Palette p{fs::path(path).filename().string(),palette_colors(read_image_file(path,768))};
        for (const auto& old : palettes) if (old.rgb == p.rgb) return;
        palettes.push_back(std::move(p));
    }

    void find_palettes(const std::string& source)
    {
        const auto colon = source.rfind(':');
        const auto file = fs::path(source.substr(colon+1));
        const auto custom = file.stem().string() + ".PAL";
        const auto* info = sprite_theater(file);
        const bool icon = !info && sprite.width == 60 && sprite.height == 48;
        const std::string suffix = info ? info->Suffix : "TEM";
        const auto unit = "UNIT" + suffix + ".PAL";
        std::string menu;
        for (const auto& image : interface_images)
            if (!strcasecmp(file.filename().c_str(),image.name)) menu = image.palette;
        const std::array<std::string,8> names{menu,custom,icon ? "CAMEO.PAL" : unit,
            "ISO" + suffix + ".PAL","ANIM.PAL","SIDEBAR.PAL",icon ? unit : "CAMEO.PAL","MOUSEPAL.PAL"};
        auto try_dir = [&](const std::string& prefix) {
            for (const auto& leaf : names) {
                if (leaf.empty()) continue;
                try {
                    add_palette(prefix + leaf);
                } catch (const std::exception&) {
                    // Missing optional palettes are common for loose sprites.
                }
            }
        };
        if (colon != source.npos) try_dir(source.substr(0,colon+1));
        if (file.has_parent_path()) try_dir(file.parent_path().string() + "/");
        try_dir("");
        if (palettes.empty()) {
            Palette gray;
            gray.name = "NO PALETTE / GRAYSCALE";
            for (int i = 0; i < 256; ++i) gray.rgb[i] = rgb(i*0x010101);
            palettes.push_back(std::move(gray));
        }
    }

    Picture(const char* path, const char* palette)
    {
        if (!path || !*path) throw std::invalid_argument("missing picture");
        std::string source(path);
        name = fs::path(source.substr(source.rfind(':')+1)).filename().string();
        auto ext = fs::path(name).extension();
        if (!strcasecmp(ext.c_str(),".pcx")) {
            if (palette) throw std::invalid_argument("PCX uses embedded colors");
            pcx = decode_pcx(read_image_file(source,64*1024*1024));
        } else if (!strcasecmp(ext.c_str(),".shp") || sprite_theater(name)) {
            indexed = true;
            data = read_image_file(source,64*1024*1024);
            sprite = read_shp_frame(data,0);
            if (palette) add_palette(palette);
            else find_palettes(source);
        } else {
            throw std::invalid_argument("expected SHP or PCX");
        }
    }

    int width() const { return indexed ? sprite.width : pcx.width; }
    int height() const { return indexed ? sprite.height : pcx.height; }
    bool can_pair() const { return indexed && sprite.count % 2 == 0; }
    bool paired() const { return !shadow.pixels.empty(); }
    unsigned count() const { return indexed ? sprite.count / (paired() ? 2 : 1) : 1; }

    // SHP does not distinguish ordinary animation frames from shadow masks.
    // Only pair the halves at the user's request, including during playback.
    void toggle_shadow()
    {
        if (!can_pair()) return;
        if (paired()) {
            shadow = {};
            return;
        }
        const unsigned half = sprite.count / 2;
        if (frame < half) {
            shadow = read_shp_frame(data,frame+half);
        } else {
            auto body = read_shp_frame(data,frame-half);
            shadow = std::move(sprite);
            sprite = std::move(body);
            frame -= half;
        }
    }

    void step(int delta)
    {
        if (count() <= 1) return;
        const unsigned next = (int(frame) + int(count()) + delta) % int(count());
        if (paired()) shadow = read_shp_frame(data,next+count());
        sprite = read_shp_frame(data,next);
        frame = next;
    }

    Color pixel(int offset, Color background) const
    {
        if (!indexed) return pcx.pixels[offset];
        unsigned i = sprite.pixels[offset];
        if (i) return palettes[selected].rgb[i];
        if (paired() && shadow.pixels[offset]) return (background & 0xf7de) >> 1;
        return background;
    }

    void describe() const
    {
        std::printf("ra2: %s %dx%d, frames %u, colors %s\n", indexed ? "SHP" : "PCX",
                    width(),height(),count(),indexed ? palettes[selected].name.c_str() : "embedded");
    }
};

void filename(Canvas canvas, int x, int y, int width, const std::string& name, Color color)
{
    if (i18n::draw_name(canvas,x,y,width,name,color)) return;
    std::string short_name;
    const char* p = name.c_str();
    while (*p && int(short_name.size()) < width/6) {
        auto code = SDL_StepUTF8(&p,nullptr);
        short_name += code >= 32 && code < 127 ? char(code) : '?';
    }
    canvas.literal(x,y+3,short_name,color);
}

struct Viewer {
    static constexpr int width = 960, height = 640, top = 82, bottom = 547;
    static constexpr int factors[] = {1,2,4,8,16,32,48,64,96,128,192,256};
    static constexpr int unit = 16;
    Picture& picture;
    Screen screen{width,height};
    int zoom = 4, x = 0, y = 0, background = 0;
    bool playing = false;

    explicit Viewer(Picture& image) : picture(image) { fit(); }

    int scaled(int extent) const { return std::max(1,extent*factors[zoom]/unit); }

    void fit()
    {
        x = y = 0;
        zoom = 8;
        while (zoom && (scaled(picture.width()) > width-48 ||
                        scaled(picture.height()) > bottom-top-28)) --zoom;
    }

    void draw_pixels(Canvas c)
    {
        const int w = scaled(picture.width()), h = scaled(picture.height());
        const int dx = std::max(0,(w-width+1)/2), dy = std::max(0,(h-bottom+top+1)/2);
        x = std::clamp(x,-dx,dx);
        y = std::clamp(y,-dy,dy);
        const int left = (width-w)/2 - x, above = top+(bottom-top-h)/2 - y;
        const Color a = background == 1 ? rgb(0x10181c) : background == 2 ? rgb(0xe0e3dc) : rgb(0x22363e);
        const Color b = background ? a : rgb(0x293f48);
        const int x0 = std::max(0,left), x1 = std::min(width,left+w);
        for (int row = std::max(top,above); row < std::min(bottom,above+h); ++row) {
            auto* dst = c.pixels + row*c.pitch;
            const int base = ((row-above)*picture.height()/h)*picture.width();
            for (int col = x0; col < x1; ++col) {
                const int index = base+(col-left)*picture.width()/w;
                dst[col] = picture.pixel(index,((row/12+col/12)&1) ? a : b);
            }
        }
    }

    bool draw()
    {
        return screen.draw([&](Canvas canvas) {
            canvas.box(0,0,width,height,dark);
            canvas.label(26,22,picture.indexed ? "SHP" : "PCX",paper,3);
            filename(canvas,108,26,430,picture.name,paper);
            char label[80];
            std::snprintf(label,sizeof(label),"%d X %d    %u / %u    %d%%",
                          picture.width(),picture.height(),picture.frame+1,picture.count(),factors[zoom]*100/unit);
            canvas.literal(width-26-12*std::strlen(label),26,label,cyan,2);
            if (picture.indexed) {
                canvas.label(26,56,"P  PALETTE",muted,1);
                const auto& name = picture.palettes[picture.selected].name;
                if (name == "NO PALETTE / GRAYSCALE") canvas.label(108,55,name.c_str(),amber,1);
                else filename(canvas,108,54,560,name,cyan);
                if (picture.can_pair())
                    canvas.label(674,55,picture.paired() ? "H SHADOW ON" : "H PAIR SHADOW",
                                 picture.paired() ? cyan : muted,1);
                if (picture.count() > 1)
                    canvas.label(810,55,playing ? "PLAYING" : "PAUSED",playing ? cyan : amber,1);
            } else canvas.label(26,56,"EMBEDDED COLORS",muted,1);
            canvas.box(0,top-1,width,1,border);
            canvas.box(0,bottom,width,1,border);
            draw_pixels(canvas);
            canvas.label(26,570,"+/- ZOOM   W A S D PAN   HOME FIT   ESC BACK",paper);
            if (picture.indexed) {
                canvas.label(26,606,"B BACKGROUND",cyan);
                if (picture.count() > 1)
                    canvas.label(248,606,"LEFT/RIGHT FRAME   SPACE PLAY/PAUSE",muted);
            }
        });
    }

    bool input(int key)
    {
        if (key & WWKEY_RLS_BIT) return false;
        switch (key & 255) {
        case VK_LEFT: case VK_RIGHT:
            picture.step((key&255) == VK_RIGHT ? 1 : -1);
            playing = false;
            break;
        case VK_ADD: case VK_OEM_PLUS: zoom = std::min(zoom+1,int(std::size(factors))-1); break;
        case VK_SUBTRACT: case VK_OEM_MINUS: zoom = std::max(zoom-1,0); break;
        case VK_HOME: fit(); break;
        case VK_SPACE: playing = picture.count()>1 && !playing; break;
        case 'W': y -= 40; break;
        case 'A': x -= 40; break;
        case 'S': y += 40; break;
        case 'D': x += 40; break;
        case 'B': background = (background+1)%3; break;
        case 'H':
            picture.toggle_shadow();
            if (picture.count() == 1) playing = false;
            break;
        case 'P':
            if (picture.indexed) picture.selected = (picture.selected+1)%picture.palettes.size();
            break;
        default: return false;
        }
        return true;
    }

    void samples(const char* label, Color background) const
    {
        std::printf("ra2: %s",label);
        for (int i = 0; i < std::min(6,picture.width()*picture.height()); ++i)
            std::printf(" %04x",unsigned(picture.pixel(i,background)));
        std::putchar('\n');
    }

    bool test()
    {
        const int initial = zoom;
        const unsigned frames = picture.count();
        // Report a few unscaled pixels for the decoder fixtures.
        samples("pixels",0);
        for (auto key : {SDL_SCANCODE_SPACE,SDL_SCANCODE_RIGHT,SDL_SCANCODE_LEFT,
                         SDL_SCANCODE_H,SDL_SCANCODE_LEFT,SDL_SCANCODE_H,SDL_SCANCODE_P,
                         SDL_SCANCODE_B,SDL_SCANCODE_MINUS,SDL_SCANCODE_D,SDL_SCANCODE_HOME}) {
            if (!events::push_key(key)) return false;
            const auto start = SDL_GetTicks();
            bool handled = false;
            while (MainWindow && SDL_GetTicks()-start < 1500) {
                if (!Keyboard->Check()) Sleep(1);
                else if (input(Keyboard->Get())) { handled = true; break; }
            }
            if (!handled || !MainWindow || !draw()) return false;
            if (key == SDL_SCANCODE_RIGHT) {
                if (picture.frame != unsigned(picture.count()>1)) return false;
                samples("next",0);
            }
            if (key == SDL_SCANCODE_H && picture.paired()) {
                if (picture.count()*2 != frames || picture.frame) return false;
                samples("paired",0xffff);
            }
            if (key == SDL_SCANCODE_LEFT && picture.paired() && picture.frame != picture.count()-1) return false;
            if (key == SDL_SCANCODE_SPACE && playing != (picture.count()>1)) return false;
        }
        if (picture.paired() || picture.count() != frames) return false;
        const unsigned expected = picture.can_pair() ? frames/2-1 : frames-1;
        return picture.frame == expected && !playing && background == 1 && !x && !y && zoom == initial &&
               picture.selected == unsigned(picture.palettes.size()>1);
    }
};
} // namespace

bool is_theater_image(const char* name)
try {
    if (!name || !sprite_theater(name)) return false;
    const fs::path path(name);
    if (!path.has_parent_path()) return check_sheet(name);
    files::FileAlias selected(fs::absolute(path).lexically_normal().c_str());
    return check_sheet(selected.name());
} catch (const std::exception&) {
    return false;
}

int image_view(const char* name, bool self_test, const char* palette)
try {
    Packages packages;
    packages.mount_core();
    packages.mount_images();
    if (const auto* info = sprite_theater(name ? name : ""); info && info != &Theaters[THEATER_TEMPERATE])
        for (const auto& file : tiles::theater_archives(info->Name)) packages.optional(file.c_str());
    Picture picture(name,palette);
    picture.describe();
    Viewer viewer(picture);
    if (!viewer.draw()) return 1;
    if (self_test) return viewer.test() ? 0 : 1;

    auto next = SDL_GetTicks();
    while (MainWindow) {
        bool dirty = false;
        while (MainWindow && Keyboard->Check()) {
            const int key = Keyboard->Get();
            if ((key & 255) == VK_ESCAPE) return 0;
            dirty |= viewer.input(key);
        }
        const auto now = SDL_GetTicks();
        if (GameInFocus && viewer.playing && now >= next) {
            picture.step(1);
            next = now+100;
            dirty = true;
        }
        if (dirty && MainWindow && !viewer.draw()) return 1;
        Sleep(GameInFocus ? 16 : 80);
    }
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"ra2: cannot open image %s: %s\n",name ? name : "",e.what());
    return 1;
}
} // namespace ra2::game
