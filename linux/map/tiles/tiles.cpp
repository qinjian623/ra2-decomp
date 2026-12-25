// SPDX-License-Identifier: GPL-3.0-or-later
#include "tiles.h"
#include "field_art.h"
#include <istream>
#include <iterator>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>
#include "always.h"
#include "globals.h"
#include "_map.h"
#include "_rect.h"
#include "_surface.h"
#include "_tactica.h"
#include "_theater.h"
#include "abuffer.h"
#include "alphalighting.h"
#include "bsurface.h"
#include "ccfile.h"
#include "cell.h"
#include "ccini.h"
#include "dsurface.h"
#include "isotype.h"
#include "lightcon.h"
#include "palette.h"
#include "ramp.hh"
#include "tactical.h"
#include "tracker.h"
#include "zbuffer.h"

namespace ra2::tiles {
namespace {
const TheaterDataType* find_theater(const char* theater)
{
    if (theater) {
        for (const auto& info : Theaters)
            if (!strcasecmp(theater, info.Name)) return &info;
    }
    return nullptr;
}

// The game's tile blitter reads these globals even for off-screen surfaces.
// Keep the active game's buffers and tactical origin intact between calls.
struct Buffers {
    ABuffer* alpha = AlphaBuffer;
    ZBuffer* depth = DepthBuffer;
    Rect bounds = TacticalRect;
    Buffers(ABuffer& a, ZBuffer& z, Rect rect)
    {
        AlphaBuffer = &a;
        DepthBuffer = &z;
        TacticalRect = rect;
    }
    ~Buffers()
    {
        AlphaBuffer = alpha;
        DepthBuffer = depth;
        TacticalRect = bounds;
    }
};

// A viewer can outlive a simulation reset. Keep its tiles out of the
// type lists that the running game enumerates, saves and destroys.
std::unique_ptr<IsometricTileTypeClass> make_type()
{
    auto type = std::make_unique<IsometricTileTypeClass>(ISOTILE_CLEAR, 0, 0, "IsoView", true);
    AbstractTypes.Delete(type.get());
    ObjectTypeClass::ObjectTypes.Delete(type.get());
    AbstractTypePtrTracker.Delete(type.get());
    return type;
}

struct Source {
    std::string filename;
    std::unique_ptr<IsometricTileTypeClass> tile;
    bool tried = false;

    bool load(const char* name)
    {
        if (!name || !*name || std::strlen(name) >= sizeof(IsometricTileTypeClass::Filename))
            return false;
        auto loaded = make_type();
        std::strcpy(loaded->Filename, name);
        if (!loaded->Load_Tile_Data()) return false;
        tile = std::move(loaded);
        return true;
    }
    IsometricTileTypeClass* get()
    {
        if (!tile && !tried && !filename.empty()) {
            tried = true;
            load(filename.c_str());
        }
        return tile.get();
    }
};
} // namespace

std::vector<std::string> theater_archives(const char* theater)
{
    std::vector<std::string> result;
    const auto* info = find_theater(theater);
    if (info) {
        if (info == &Theaters[THEATER_TEMPERATE]) result.emplace_back("TEMPMD.MIX");
        if (info == &Theaters[THEATER_SNOW]) result.emplace_back(std::string(info->Root) + "MD.MIX");
        result.emplace_back(std::string(info->Root) + ".MIX");
        result.emplace_back(std::string(info->Suffix) + ".MIX");
        result.emplace_back(std::string(info->PaletteFileName) + "MD.MIX");
        result.emplace_back(std::string(info->IsoRoot) + ".MIX");
    }
    return result;
}

Point project(int cell_x, int cell_y, int level)
{
    Point p{};
    Tactical::Rectangular_To_Isometric(cell_x, cell_y, p.x, p.y);
    p.y -= 15 * level;
    return p;
}

namespace {
bool read_palette(const TheaterDataType& info, Renderer::Palette& colors)
{
    const auto name = std::string("ISO") + info.Suffix + ".PAL";
    CCFileClass file(name.c_str());
    return file.Is_Available() && file.Size() == int(colors.size()) &&
           file.Read(colors.data(), colors.size()) == int(colors.size()) &&
           *std::max_element(colors.begin(),colors.end()) <= 63;
}

void convert_palette(const Renderer::Palette& colors, PaletteClass& palette)
{
    for (int i = 0; i < 256; ++i) {
        const auto* c = &colors[3*i];
        palette[i] = RGBClass(c[0] << 2, c[1] << 2, c[2] << 2);
    }
}

struct TileBank {
    std::vector<Source> tiles;
    std::vector<std::pair<int,int>> inserted;

    bool read_control(const TheaterDataType& info)
    {
        const std::string root = info.Root;
        CCFileClass control((root + "MD.INI").c_str());
        // Only a missing expansion catalog permits the original tile IDs.
        // A malformed MD file must not silently select a different layout.
        if (!control.Is_Available()) {
            if (!control.Set_Name((root + ".INI").c_str()) || !control.Is_Available()) return false;
        }
        CCINIClass ini;
        const int size = control.Size();
        if (size <= 0 || size > 8*1024*1024 || !ini.Load(control,false,false)) return false;
        int original = 0;
        for (int set = 0; set < 10000; ++set) {
            char section[24], prefix[64];
            std::snprintf(section,sizeof(section),"TileSet%04d",set);
            const int count = ini.Get_Int(section,"TilesInSet",-1);
            if (count == -1) break;
            const int old = ini.Get_Int(section,"LastTilesInSet",-1);
            if (count < 0 || count > ISOTILE_NONE-int(tiles.size()) ||
                old < -1 || std::max(old,count) > ISOTILE_NONE-original) return false;
            original += old < 0 ? count : old;
            if (old >= 0 && old != count) inserted.emplace_back(original,count-old);
            ini.Get_String(section,"FileName","TILE",prefix,sizeof(prefix));
            if (!*prefix || std::strpbrk(prefix,":/\\")) return false;
            for (int i = 1; i <= count; ++i) {
                char name[sizeof(IsometricTileTypeClass::Filename)];
                auto& item = tiles.emplace_back();
                const int n = std::snprintf(name,sizeof(name),"%s%02d.%s",prefix,i,info.Suffix);
                if (n > 0 && n < int(sizeof(name))) item.filename = name;
            }
        }
        return !tiles.empty();
    }

    int resolve(int raw) const
    {
        int result = raw;
        for (auto& [limit, delta] : inserted) {
            if (limit > raw) break;
            result += delta;
        }
        return result;
    }

    IsometricTileTypeClass* get(int id, int& subtile)
    {
        if (id < 0 || id > ISOTILE_NONE || subtile < 0) return nullptr;
        const int index = id == ISOTILE_NONE ? 0 : resolve(id);
        if (index < 0 || index >= int(tiles.size())) return nullptr;
        auto* tile = tiles[index].get();
        if (id == ISOTILE_NONE) subtile = 0;
        return tile && tile->Is_Tile_Index_Valid(subtile,false) ? tile : nullptr;
    }
};

} // namespace

struct TerrainCatalog::Impl : TileBank {
    const TheaterDataType* theater = nullptr;
    std::optional<Renderer::Palette> colors;
};

TerrainCatalog::TerrainCatalog(const char* theater)
{
    if (auto* info = find_theater(theater)) {
        auto bank = std::make_unique<Impl>();
        bank->theater = info;
        if (bank->read_control(*info)) impl = std::move(bank);
    }
}
void TerrainCatalog::freeze()
{
    if (!impl || !impl->theater) return;
    for (auto& source : impl->tiles) source.tried = true;
    Renderer::Palette palette;
    if (read_palette(*impl->theater, palette)) impl->colors = palette;
    impl->theater = nullptr;
}

TerrainCatalog::~TerrainCatalog() = default;
bool TerrainCatalog::valid() const { return bool(impl); }

std::optional<TileInfo> TerrainCatalog::lookup(int id, int subtile)
{
    auto* tile = impl ? impl->get(id,subtile) : nullptr;
    if (!tile) return std::nullopt;
    auto* set = static_cast<const IsoTileSet*>(tile->Get_Image_Data());
    auto* record = set->Fetch_Record_Pointer(subtile);
    int ramp = tile->Ramp_Type(subtile);
    if (unsigned(record->TileType) >= 16 || ramp < RAMP_NONE || ramp >= RAMP_COUNT)
        return std::nullopt;
    return TileInfo{tile->Land_Type(subtile),ramp,record->Height,
                    id == ISOTILE_NONE ? 0 : impl->resolve(id),subtile};
}

namespace {
FieldLayer* chapter_art[17]{};
}

void FieldArt::select(unsigned chapter)
{
    auto* layer = chapter < std::size(chapter_art) ? chapter_art[chapter] : nullptr;
    field_layer = layer ? layer : chapter_art[0];
}

struct FieldArt::Impl : TileBank {
    std::vector<FieldTile> cells;
    PaletteClass palette;
    std::unique_ptr<LightConvertClass> drawer;
    FieldLayer layer{};
    int loaded = 0;
};

FieldArt::FieldArt(Surface& target, const char* theater, std::istream& cells, unsigned chapter)
{
    auto* info = find_theater(theater);
    Renderer::Palette colors;
    if (!info || chapter >= std::size(chapter_art) || chapter_art[chapter] ||
        !read_palette(*info, colors) || target.Bytes_Per_Pixel() != 2) return;
    auto bank = std::make_unique<Impl>();
    if (!bank->read_control(*info)) return;
    bank->cells.resize(MAP_CELL_TOTAL);
    int x, y, id, sub;
    while (cells >> x >> y >> id >> sub) {
        if (unsigned(x) >= MAP_CELL_W || unsigned(y) >= MAP_CELL_H) continue;
        auto* type = bank->get(id, sub);
        if (!type) continue;
        auto* set = static_cast<const IsoTileSet*>(type->Get_Image_Data());
        auto* record = set->Fetch_Record_Pointer(sub);
        const int ramp = type->Ramp_Type(sub);
        if (unsigned(record->TileType) >= 16 || ramp < RAMP_NONE || ramp >= RAMP_COUNT) continue;
        if (record->IsHasExtraData) {
            // The map and its files can change between inspection and play.
            // Reject extensions larger or farther away than the whole field.
            constexpr int extent = MAP_CELL_W * 60;
            auto outside = [](long long delta) { return delta < -extent || delta > extent; };
            if (record->ExtraWidth > extent || record->ExtraHeight > extent ||
                outside(static_cast<long long>(record->ExtraX) - record->X) ||
                outside(static_cast<long long>(record->ExtraY) - record->Y)) continue;
        }
        bank->cells[y * MAP_CELL_W + x] = {type, sub};
        ++bank->loaded;
    }
    if (!bank->loaded) return;
    convert_palette(colors, bank->palette);
    bank->drawer = std::make_unique<LightConvertClass>(
        bank->palette, bank->palette, target, 1000, 1000, 1000, true);
    bank->layer = {bank->cells.data(), bank->drawer.get(), MAP_CELL_W, MAP_CELL_H, 0};
    impl = std::move(bank);
    chapter_art[chapter] = &impl->layer;
    if (chapter <= 1) select(chapter);
}

FieldArt::~FieldArt()
{
    if (!impl) return;
    for (auto& layer : chapter_art)
        if (layer == &impl->layer) layer = nullptr;
    if (field_layer == &impl->layer) field_layer = nullptr;
}
int FieldArt::count() const { return impl ? impl->loaded : 0; }
unsigned FieldArt::draws() const { return impl ? impl->layer.drawn : 0; }

struct Renderer::Impl : TileBank {
    std::shared_ptr<const TerrainCatalog> custom;

    IsometricTileTypeClass* get(int id, int& subtile)
    {
        return custom ? custom->impl->get(id,subtile) : TileBank::get(id,subtile);
    }

    Surface& surface;
    Rect clip;
    PaletteClass palette;
    std::unique_ptr<LightConvertClass> drawer;
    ABuffer alpha;
    ZBuffer depth;
    AlphaLightingRemapInitClass lighting;
    AlphaLightingRemapClass* remap = nullptr;

    explicit Impl(Surface& target)
        : surface(target), clip(target.Get_Rect()), alpha(clip), depth(clip) {}

    ~Impl() { lighting.Deinit(remap); }

    void init(const Palette& colors)
    {
        if (surface.Bytes_Per_Pixel() != 2 || DSurface::Get_Primary_Color_Mode() != COLORMODE_565) return;
        convert_palette(colors, palette);
        // Draw_Tile uses the intensity translator directly. Keep its shared
        // lighting table alive between cells instead of rebuilding 64K entries.
        drawer = std::make_unique<LightConvertClass>(palette,palette,surface,1000,1000,1000,true);
        remap = lighting.Init(NUM_INTENSITY_LEVELS);
    }

    void read_theater(const TheaterDataType& info)
    {
        // Read only the tile catalog. Read_Control_File would replace the
        // active game's global theater, slopes, bridges and drawer lists.
        Palette colors;
        if (read_palette(info, colors) && read_control(info)) init(colors);
    }
};

Renderer::Renderer(Surface& surface, const char* theater, std::shared_ptr<const TerrainCatalog> custom)
{
    if (custom) {
        if (!custom->impl || !custom->impl->colors) return;
        impl = std::make_unique<Impl>(surface);
        impl->init(*custom->impl->colors);
        impl->custom = std::move(custom);
    } else if (const auto* info = find_theater(theater)) {
        impl = std::make_unique<Impl>(surface);
        impl->read_theater(*info);
    }
}

Renderer::Renderer(Surface& surface, const Palette& palette)
    : impl(std::make_unique<Impl>(surface))
{
    impl->init(palette);
}

Renderer::~Renderer() = default;

bool Renderer::valid() const { return impl && impl->drawer; }

bool Renderer::set_clip(int x, int y, int width, int height)
{
    if (!valid() || x < 0 || y < 0 || width <= 0 || height <= 0 ||
        width > impl->surface.Get_Width()-x || height > impl->surface.Get_Height()-y) return false;
    impl->clip = Rect(x,y,width,height);
    return true;
}

void Renderer::begin_frame()
{
    if (valid()) impl->depth.Fill(0xffff);
}

bool Renderer::load(int id, const char* filename)
{
    if (!valid() || impl->custom || id < 0 || id >= ISOTILE_NONE) return false;
    const int index = impl->resolve(id);
    if (index < 0 || index >= ISOTILE_NONE) return false;
    if (index >= int(impl->tiles.size())) impl->tiles.resize(index+1);
    return impl->tiles[index].load(filename);
}

int Renderer::ramp(int id, int subtile)
{
    auto* tile = valid() ? impl->get(id,subtile) : nullptr;
    return tile ? tile->Ramp_Type(subtile) : 0;
}

bool Renderer::draw(int id, int subtile, int left, int top, int level, int brightness)
{
    if (!valid() || brightness < 0 || brightness > 2000) return false;
    auto* tile = impl->get(id,subtile);
    if (!tile) return false;
    Buffers buffers(impl->alpha,impl->depth,impl->surface.Get_Rect());
    tile->Draw_Tile(impl->drawer.get(),subtile,impl->surface,left,top,impl->clip,level,brightness,
                    true,0,false,false,false,0);
    return true;
}

namespace {
// The temporary layer changes only the drawer and brightness of a cell.
// Every other field, including occupancy, terrain and references, stays live.
struct CellLight {
    CellClass* cell;
    LightConvertClass* drawer;
    short brightness;
};

// Draw_Tiles expects the original global map, active tile table and camera.
// Restore them even when a needed tile cannot be loaded during a frame.
struct FrameState {
    Surface* logical = LogicalSurface;
    int count = CellCount;
    int x = TacticalMap->TacPixelX, y = TacticalMap->TacPixelY;
    unsigned iter_x = Map.IterX, iter_y = Map.IterY, column = Map.IterColumn;
    CellClass** next = Map.IterCell;
    std::vector<CellLight>& saved;

    explicit FrameState(std::vector<CellLight>& cells) : saved(cells) {}
    ~FrameState()
    {
        for (auto& entry : saved) {
            entry.cell->Drawer = entry.drawer;
            entry.cell->TileBrightness = entry.brightness;
        }
        saved.clear();
        while (IsometricTileTypes.Count()) {
            int last = IsometricTileTypes.Count()-1;
            IsometricTileTypes[last] = nullptr;
            IsometricTileTypes.Delete_Index(last);
        }
        Map.IterX = iter_x;
        Map.IterY = iter_y;
        Map.IterColumn = column;
        Map.IterCell = next;
        TacticalMap->TacPixelX = x;
        TacticalMap->TacPixelY = y;
        LogicalSurface = logical;
        CellCount = count;
    }
};

// TMP stores a 32-bit offset. Only the 32-bit loader relocates it in place.
struct FlatTile {
    int dimensions[4] = {1,1,60,30};
#ifdef _WIN64
    std::uint32_t offset = offsetof(FlatTile, record);
#else
    IsoTileRecord* pointer = &record;
#endif
    IsoTileRecord record{};
    unsigned char pixels[900]{};

    FlatTile() { std::memset(pixels, 1, sizeof(pixels)); }
};
static_assert(offsetof(FlatTile, record) == 20 && offsetof(FlatTile, pixels) == 72);
} // namespace

struct TacticalView::Impl {
    Surface& target;
    Rect viewport;
    int radius;
    BSurface image;
    FlatTile flat;
    Renderer::Impl bank;
    std::vector<CellLight> saved;
    bool generated;

    Impl(Surface& dest, const char* theater, Rect bounds, int scale, int w, int h)
        : target(dest), viewport(bounds), radius(scale), image(w,h,2), bank(image), generated(!theater)
    {
        if (generated) {
            Renderer::Palette palette{};
            palette[3] = 9;
            palette[4] = 20;
            palette[5] = 21;
            bank.init(palette);
            auto& source = bank.tiles.emplace_back();
            source.tile = make_type();
            source.tile->ImageData = &flat;
            source.tile->Width = source.tile->Height = 1;
        } else if (auto* info = find_theater(theater)) {
            bank.read_theater(*info);
        }
    }

    bool attach()
    {
        Map.Reset_Iterator();
        while (auto* cell = Map.Iterate()) {
            const int id = cell->ITType == ISOTILE_NONE ? ISOTILE_CLEAR : int(cell->ITType);
            if (id < 0 || id >= ISOTILE_NONE) return false;
            while (IsometricTileTypes.Count() <= id)
                if (!IsometricTileTypes.Add(nullptr)) return false;
            auto*& type = IsometricTileTypes[id];
            if (!type) {
                int index = generated ? 0 : bank.resolve(id);
                if (index < 0 || index >= int(bank.tiles.size())) return false;
                type = bank.tiles[index].get();
            }
            const int sub = cell->ITType == ISOTILE_NONE ? 0 : cell->SubTile;
            if (!type || !type->Is_Tile_Index_Valid(sub,false)) return false;

            saved.push_back({cell,cell->Drawer,cell->TileBrightness});
            cell->Drawer = bank.drawer.get();
            const Cell p = cell->Fetch_CellID();
            if (generated) {
                cell->TileBrightness = (Map.In_Local_Radar(p,false) ? 1000 : 560) - 100*((p.X+p.Y)&1);
            } else if (!saved.back().drawer) {
                cell->TileBrightness = 1000;
            }
        }
        return !saved.empty();
    }

    bool present()
    {
        auto* screen = static_cast<unsigned short*>(target.Lock(viewport.Top_Left()));
        if (!screen) return false;
        auto* pixels = static_cast<const unsigned short*>(image.Lock());
        const int stride = target.Stride()/2;
        const int pitch = image.Stride()/2;
        for (int y = 0; y < viewport.Height; ++y) {
            auto* row = pixels + (y*15/radius)*pitch;
            if (radius == 15) std::copy_n(row,viewport.Width,screen);
            else for (int x = 0; x < viewport.Width; ++x) screen[x] = row[x*15/radius];
            screen += stride;
        }
        image.Unlock();
        return target.Unlock();
    }

    bool draw(int cx, int cy)
    {
        // A complete theater owned by the game already has its own tile table.
        if (!TacticalMap || !Map.Array.Length() || IsometricTileTypes.Count()) return false;
        FrameState restore(saved);
        if (!attach()) return false;
        Buffers buffers(bank.alpha,bank.depth,image.Get_Rect());
        bank.depth.Fill(0xffff);
        LogicalSurface = &image;
        TacticalMap->TacPixelX = (viewport.X-cx)*15/radius;
        TacticalMap->TacPixelY = (viewport.Y-cy)*15/radius + 15;
        image.Fill(DSurface::Build_Hicolor_Pixel(9,22,32));
        TacticalMap->Draw_Tiles(TacticalRect,TacticalRect);
        return present();
    }
};

TacticalView::TacticalView(Surface& surface, const char* theater, int x, int y, int w, int h, int radius)
{
    if (surface.Bytes_Per_Pixel() != 2 || x < 0 || y < 0 || w <= 0 || h <= 0 ||
        w > surface.Get_Width()-x || h > surface.Get_Height()-y || radius <= 0) return;
    const int width = (w*15 + radius-1)/radius, height = (h*15 + radius-1)/radius;
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) return;
    impl = std::make_unique<Impl>(surface,theater,Rect(x,y,w,h),radius,width,height);
}

TacticalView::~TacticalView() = default;

bool TacticalView::valid() const
{
    return impl && impl->bank.drawer && !impl->bank.tiles.empty() && impl->bank.tiles[0].get();
}

bool TacticalView::draw(int cx, int cy)
{
    return valid() && impl->draw(cx,cy);
}
} // namespace ra2::tiles
