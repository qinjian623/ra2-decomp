// SPDX-License-Identifier: GPL-3.0-or-later
#include "scenery.h"
#include "field_scenery.h"
#include <algorithm>
#include <array>
#include <istream>
#include <unordered_map>
#include "always.h"
#include "globals.h"
#include "_surface.h"
#include "dsurface.h"
#include "bsize.hh"
#include "sprite.h"

namespace ra2::objects {
namespace {
std::array<SceneryLayer*,17> chapters{};
constexpr std::size_t limit = 32*1024*1024;

struct Entry {
    std::string name;
    bool house;
    std::vector<int> positions;
    Sprite sprite;
    SceneryImage image;
};

struct Palettes {
    std::unique_ptr<ConvertClass> iso, unit;
};
}

struct FieldScenery::Impl {
    TheaterType theater;
    std::vector<Palettes> sources;
    std::vector<Entry> images;
    std::vector<const SceneryImage*> cells;
    SceneryLayer layer{};
    std::size_t bytes = 0;

    bool load(Entry& entry, CCINIClass& rules, CCINIClass& art)
    {
        const auto* id = entry.name.c_str();
        const bool house = entry.house;
        char graphic[32], image[32];
        rules.Get_String(id, "Image", id, graphic, sizeof(graphic));
        if (!valid_stem(graphic)) return false;
        art.Get_String(graphic, "Image", graphic, image, sizeof(image));
        // Occupancy, footprints and draw offsets still come from the trial.
        if (house && (art.Get_BSizeType(graphic, "Foundation", BSIZE_FIRST) != BSIZE_22 ||
                      rules.Get_Bool(id, "InvisibleInGame", false))) return false;
        const auto& palette = sources.back();
        auto* colors = house && !art.Get_Bool(graphic, "TerrainPalette", false) ? palette.unit.get() : palette.iso.get();
        if (!colors || bytes >= limit) return false;
        const bool suffix = art.Get_Bool(graphic, "Theater", false);
        const bool replace = house || art.Get_Bool(graphic, "NewTheater", false);
        // TerrainTypeClass::Init uses the terrain type name and theater suffix.
        // Keep custom art aliases if the original sheet is absent or unusable.
        const bool shadow = !rules.Get_Bool(id, "NoShadow", false);
        if (!house && suffix && (replace || strcasecmp(id, image)) &&
            load_sprite(entry, id, true, false, colors, shadow)) return true;
        return load_sprite(entry, image, suffix, replace, colors, shadow);
    }

    bool load_sprite(Entry& entry, const char* image, bool suffix, bool replace, ConvertClass* colors, bool shadow)
    {
        const bool house = entry.house;
        Sprite sprite;
        if (!sprite.load(image, theater, suffix, replace)) return false;
        // Keep the sprite within the trial's building depth plane.
        const auto& h = *sprite.shape();
        if (h.Width > 240 || h.Height > 288 || sprite.data.size() > limit - bytes) return false;
        const bool paired = h.Count % 2 == 0 && shadow;
        const int states = paired ? h.Count / 2 : h.Count;
        const int frames = std::min(states, house ? 4 : 2);
        std::array<bool, 4> shadows{};
        for (int n = 0; n < frames; ++n)
            if (!sprite.drawable(n, paired, &shadows[n])) return false;

        bytes += sprite.data.size();
        entry.sprite = std::move(sprite);
        entry.image = {reinterpret_cast<const ShapeSet*>(entry.sprite.shape()), colors, frames, shadows, house};
        return true;
    }
};

FieldScenery::FieldScenery(const char* name, std::istream& input)
{
    int index = 0;
    while (index < THEATER_COUNT && strcasecmp(name, Theaters[index].Name)) ++index;
    if (index == THEATER_COUNT) return;

    impl = std::make_unique<Impl>();
    impl->theater = TheaterType(index);
    std::unordered_map<std::string,std::size_t> indices;
    int kind, x, y;
    std::string id;
    while (input >> kind >> x >> y >> id) {
        if ((kind != 1 && kind != 2) || unsigned(x) >= MAP_CELL_W || unsigned(y) >= MAP_CELL_H ||
            !valid_stem(id.c_str())) continue;
        for (char& c : id)
            if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
        const bool house = kind == 2;
        auto [it, inserted] = indices.try_emplace((house ? "B/" : "T/") + id, impl->images.size());
        if (inserted) impl->images.push_back({id, house, {}, {}, {}});
        impl->images[it->second].positions.push_back(y * MAP_CELL_W + x);
    }
}

bool FieldScenery::missing() const
{
    return impl && impl->bytes < limit && std::any_of(impl->images.begin(), impl->images.end(),
        [](const Entry& e) { return !e.image.shape; });
}

void FieldScenery::load(Surface& target)
{
    if (!impl || target.Bytes_Per_Pixel() != 2) return;
    const auto& info = Theaters[impl->theater];
    Palettes colors{drawer(target, std::string("ISO") + info.Suffix + ".PAL"),
                    drawer(target, std::string("UNIT") + info.Suffix + ".PAL")};
    if (!colors.iso && !colors.unit) return;
    CCINIClass rules, art;
    read_ini(rules, "RULESMD.INI", "RULES.INI");
    read_ini(art, "ARTMD.INI", "ART.INI");
    // Each checked image keeps the converter from its own directory.
    impl->sources.push_back(std::move(colors));
    const bool supplement = impl->bytes != 0;
    int added = 0;
    for (auto& entry : impl->images)
        if (!entry.image.shape && impl->load(entry, rules, art)) ++added;
    if (!added) impl->sources.pop_back();
    else if (supplement) std::printf("ra2: %d additional scenery images from game directory\n", added);
}

bool FieldScenery::attach(unsigned chapter)
{
    if (!impl || !impl->bytes || chapter >= chapters.size() || chapters[chapter]) return false;
    int trees = 0, shelters = 0;
    impl->cells.resize(MAP_CELL_TOTAL);
    for (const auto& entry : impl->images) {
        if (!entry.image.shape) continue;
        for (int position : entry.positions) {
            impl->cells[position] = &entry.image;
            ++(entry.house ? shelters : trees);
        }
    }
    std::printf("ra2: local scenery for %d trees and %d shelters\n", trees, shelters);
    impl->layer = {impl->cells.data(), MAP_CELL_W, MAP_CELL_H, 0, 0};
    chapters[chapter] = &impl->layer;
    if (chapter <= 1) select(chapter);
    return true;
}

FieldScenery::~FieldScenery()
{
    if (!impl) return;
    for (auto& layer : chapters)
        if (layer == &impl->layer) layer = nullptr;
    if (scenery_layer == &impl->layer) scenery_layer = nullptr;
}

void FieldScenery::select(unsigned chapter)
{
    scenery_layer = chapter < chapters.size() && chapters[chapter] ? chapters[chapter] : chapters[0];
}

void FieldScenery::report(unsigned chapter) const
{
    if (!impl) return;
    if (chapter) std::printf("ra2: chapter %u ", chapter);
    else std::printf("ra2: ");
    std::printf("drew %u local trees and %u local shelters\n", impl->layer.trees, impl->layer.shelters);
}
} // namespace ra2::objects
