// SPDX-License-Identifier: GPL-3.0-or-later
#include "trial_images.h"
#include "trial_art.h"
#include "house_paint.h"
#include "infantry_frames.h"
#include "infatype.h"
#include "sprite.h"
#include "bsurface.h"
#include "building.h"
#include "draw.h"
#include <algorithm>
#include <array>
#include <strings.h>

namespace ra2::objects {
namespace {
enum class Naming { plain, suffix, letter };

Naming building_names(const CCINIClass& art, const char* section)
{
    // BuildingTypeClass::Init treats Theater as a file extension and gives
    // it precedence over NewTheater's second-letter substitution.
    if (art.Get_Bool(section,"Theater",false)) return Naming::suffix;
    return art.Get_Bool(section,"NewTheater",false) ? Naming::letter : Naming::plain;
}

struct Sheet {
    Sprite sprite;
    std::string name;
    int count = 0;
    bool shadow = false;
    unsigned draws = 0;

    bool load(const char* stem, bool shadows, bool build, std::size_t& space, Naming naming,
              std::string* filename = nullptr)
    {
        Sprite data;
        std::string actual;
        if (!data.load(stem,THEATER_TEMPERATE,naming == Naming::suffix,naming == Naming::letter,
                       filename ? &actual : nullptr)) return false;
        const auto& h = *data.shape();
        if (data.data.size() > space || h.Width > 360 || h.Height > 384) return false;
        shadow = shadows && !(h.Count & 1);
        const int frames = shadow ? h.Count/2 : h.Count;
        if (frames > 256) return false;
        // Main sheets use just intact and damaged. On a construction sheet
        // every stage and every corresponding shadow may be drawn.
        const int used = build ? frames : std::min(frames,2);
        for (int n = 0; n < used; ++n)
            if (!data.drawable(n,shadow)) return false;
        space -= data.data.size();
        sprite = std::move(data);
        name = stem;
        if (filename) *filename = std::move(actual);
        count = used;
        return true;
    }
};

struct Building {
    const char* type;
    BSizeType size = BSIZE_22;
    Sheet normal, construction;
    bool terrain = false;
};

struct Infantry {
    const char* type;
    Sprite sprite;
    InfantryFrames sequence;
    std::string name;
    int frames = 0;
    bool shadow = false;
    unsigned draws = 0;
    std::array<bool,8> directions{};
    unsigned walk = 0;

    bool load(const char* graphic, const CCINIClass& art, const CCINIClass& ini, std::size_t& space)
    {
        if (!valid_stem(graphic)) return false;
        char stem[80]{};
        art.Get_String(graphic,"Image",graphic,stem,sizeof(stem));
        Sprite data;
        if (!data.load(stem,THEATER_TEMPERATE,false,false) || data.data.size() > space) return false;
        const auto& h = *data.shape();
        if (h.Width > 192 || h.Height > 192) return false;
        // The trial's ART is generated separately. Sequence names and frame
        // numbers in this local ART only select pixels at draw time.
        const bool split = !(h.Count & 1) && (h.Count != 8 || art.Is_Present(graphic,"Sequence"));
        const bool want_shadow = ini.Get_Bool("InfantryShadows",type,
            split && !art.Get_Bool(graphic,"NoShadow",false));
        if (want_shadow && (h.Count & 1)) return false;
        const int count = want_shadow ? h.Count/2 : h.Count;
        if (!sequence.read(art,graphic,count)) return false;
        space -= data.data.size();
        sprite = std::move(data);
        name = stem;
        frames = count;
        shadow = want_shadow;
        return true;
    }
};

struct Icon {
    const char* type;
    Sprite sprite;
    Cameo view{};
    std::array<unsigned short,60*48> pixels{};
    unsigned draws = 0;

    static bool read(Sprite& data, const char* stem)
    {
        return data.load(stem,THEATER_TEMPERATE,false,false) && data.data.size() <= 512*1024 &&
               data.shape()->Width == 60 && data.shape()->Height == 48 && data.frame(0);
    }

    bool load(const char* stem, ConvertClass* colors)
    {
        Sprite data;
        if (!colors || !read(data,stem)) return false;
        sprite = std::move(data);
        view = {reinterpret_cast<const ShapeSet*>(sprite.shape()),colors,pixels.data()};
        return true;
    }

    const Cameo* get()
    {
        if (!view.shape) return nullptr;
        // Render once through the original blitter for the Linux panel.
        // The original sidebar can use the loaded SHP directly.
        if (!draws) {
            BSurface image(60,48,2,pixels.data());
            Draw_Shape(image,*view.drawer,view.shape,0,Point2D(0,0),Rect(0,0,60,48),SHAPE_WIN_REL);
        }
        ++draws;
        return &view;
    }
};
} // namespace

std::string probe_cameo(const CCINIClass& art, const char* section)
{
    char stem[80];
    PaletteClass colors;
    Sprite data;
    if (!section || !valid_stem(section) || !art.Get_String(section,"Cameo","",stem,sizeof(stem)) ||
        !read_palette(colors,"CAMEO.PAL") || !Icon::read(data,stem)) return {};
    return std::string(stem) + ".SHP";
}

SpriteProbe probe_sprite(const CCINIClass& art, const char* section, bool infantry)
{
    SpriteProbe out;
    if (!section || !valid_stem(section)) return out;
    out.cameo = probe_cameo(art,section);
    PaletteClass colors;
    std::size_t space = 48*1024*1024;
    if (infantry) {
        Infantry item{"Walker"};
        CCINIClass defaults;
        if (!read_palette(colors,"UNITTEM.PAL") || !item.load(section,art,defaults,space)) return out;
        // The renderer checks one frame at a time. Check a full cycle in
        // each of the eight directions, including the corresponding masks.
        auto complete = [&](DoType action) {
            for (int dir = 0; dir < 32; dir += 4) {
                const int first = item.sequence.at(action,dir,0,1,0,0);
                for (int step = 0; step < item.frames; ++step) {
                    const int n = item.sequence.at(action,dir,step,1,0,0);
                    if (step && n == first) break;
                    if (!item.sprite.drawable(n,item.shadow)) return false;
                }
            }
            return true;
        };
        out.ready = complete(DO_STAND_READY);
        out.guard = complete(DO_STAND_GUARD);
        out.walk = complete(DO_WALK);
        out.fire = complete(DO_FIRE_WEAPON);
        if (out.ready || out.guard || out.walk || out.fire) {
            out.image = item.name + ".SHP";
            out.frames = item.frames;
            out.shadow = item.shadow;
        }
        return out;
    }
    if (art.Is_Present(section,"Foundation")) {
        switch (art.Get_BSizeType(section,"Foundation",BSIZE_FIRST)) {
            case BSIZE_22: out.foundation = "2x2"; break;
            case BSIZE_33: out.foundation = "3x3"; break;
            case BSIZE_53: out.foundation = "5x3"; break;
            default: out.foundation = "unsupported"; return out;
        }
    }
    const bool terrain = art.Get_Bool(section,"TerrainPalette",false);
    if (!read_palette(colors,terrain ? "ISOTEM.PAL" : "UNITTEM.PAL")) return out;
    const auto naming = building_names(art,section);
    char stem[80];
    Sheet sheet;
    art.Get_String(section,"Image",section,stem,sizeof(stem));
    if (sheet.load(stem,true,false,space,naming,&out.image)) {
        out.frames = sheet.count;
        out.shadow = sheet.shadow;
    }
    if (art.Get_String(section,"Buildup","",stem,sizeof(stem)) &&
        sheet.load(stem,true,true,space,naming,&out.buildup)) out.stages = sheet.count;
    return out;
}

struct TrialArt::Impl {
    HousePaint unit;
    std::unique_ptr<ConvertClass> iso, colors;
    std::array<Building,11> buildings{{{"Hub"},{"Post"},{"Works",BSIZE_53},{"Plant",BSIZE_33},
        {"Power"},{"Watch"},{"Pad"},{"Dock",BSIZE_33},{"Revenue"},{"Clinic"},{"Garage"}}};
    std::array<Infantry,2> infantry{{{"Walker"},{"Fixer"}}};
    std::array<Icon,16> icons{{{"Hub"},{"Constructor"},{"Post"},{"Works"},{"Plant"},{"Power"},{"Watch"},{"Pad"},{"Dock"},
        {"Walker"},{"Fixer"},{"Probe"},{"Collector"},{"Kite"},{"Launch"},{"Ferry"}}};
    static inline Impl* installed = nullptr;

    static LocalFrame body(const InfantryClass& soldier, int tick)
    {
        if (!soldier.House || !soldier.Class || !soldier.Class->DoControls) return {};
        DoType action = soldier.Doing;
        if (action == DO_NOTHING) action = DO_STAND_READY;
        if (unsigned(action) >= DO_COUNT) return {};
        for (auto& item : installed->infantry) {
            if (!item.frames || strcasecmp(item.type,soldier.Class->Name())) continue;
            const int direction = soldier.Is_JumpJet() && soldier.TarCom && !soldier.Class->JumpJetTurn ?
                soldier.GetTargetDirection(soldier.TarCom).As_Dir32() : soldier.PrimaryFacing.Current().As_Dir32();
            int n = item.sequence.at(action,direction,soldier.Fetch_Stage(),
                                     soldier.Class->DoControls[action].Count,soldier.Fetch_Rate(),tick);
            bool shadow;
            if (!item.sprite.drawable(n,item.shadow,&shadow)) return {};
            auto* paint = installed->unit.colors(*soldier.House);
            if (!paint) return {};
            ++item.draws;
            item.directions[InfantryClass::HumanShape[direction]] = true;
            if (action == DO_WALK) ++item.walk;
            return {reinterpret_cast<const ShapeSet*>(item.sprite.shape()),paint,n,shadow};
        }
        return {};
    }

    static LocalFrame frame(const BuildingClass& object, bool build, int n, int stages)
    {
        if (n < 0 || !object.House) return {};
        for (auto& item : installed->buildings) {
            Sheet& sheet = build ? item.construction : item.normal;
            if (!sheet.count || strcasecmp(item.type,object.Class->Name())) continue;
            auto* paint = item.terrain ? installed->iso.get() : installed->unit.colors(*object.House);
            if (!paint) return {};
            // The engine already reverses construction progress for a sale.
            // Only scale the displayed stage, never change the original timer.
            if (build) n = stages > 1 ? std::min(n,stages-1)*(sheet.count-1)/(stages-1) : 0;
            else n = std::min(n,sheet.count-1);
            bool shadow;
            if (!sheet.sprite.drawable(n,sheet.shadow,&shadow)) return {};
            ++sheet.draws;
            return {reinterpret_cast<const ShapeSet*>(sheet.sprite.shape()),paint,n,shadow};
        }
        return {};
    }

    static const Cameo* icon(const char* name)
    {
        for (auto& item : installed->icons)
            if (item.view.shape && !strcasecmp(item.type,name)) return item.get();
        return nullptr;
    }
};

TrialArt::TrialArt(Surface& target, const CCINIClass& ini, const CCINIClass& art)
{
    if (Impl::installed || target.Bytes_Per_Pixel() != 2) return;
    auto bank = std::make_unique<Impl>();
    bool buildings = false, infantry = false, icons = false;
    if (ini.Is_Present("BuildingImages") || ini.Is_Present("BuildingBuildups") || ini.Is_Present("InfantryImages")) {
        const bool has_unit = read_palette(bank->unit.palette,"UNITTEM.PAL");
        bank->iso = drawer(target,"ISOTEM.PAL");
        std::size_t space = 48*1024*1024;
        for (auto& item : bank->buildings) {
            char image[80]{}, build[80]{};
            ini.Get_String("BuildingImages",item.type,"",image,sizeof(image));
            ini.Get_String("BuildingBuildups",item.type,"",build,sizeof(build));
            if (!*image && !*build) continue;
            // The local file may name the SHP itself or its artwork section.
            // Never import rules, names or unit definitions into the trial.
            const bool section = valid_stem(image) && art.Is_Present(image);
            const auto naming = section ? building_names(art,image) : Naming::plain;
            const bool match = !section || !art.Is_Present(image,"Foundation") ||
                art.Get_BSizeType(image,"Foundation",BSIZE_FIRST) == item.size;
            item.terrain = section && art.Get_Bool(image,"TerrainPalette",false);
            const bool colors = item.terrain ? bool(bank->iso) : has_unit;
            const bool shadows = ini.Get_Bool("BuildingShadows",item.type,true);
            char base[80];
            if (section) {
                art.Get_String(image,"Image",image,base,sizeof(base));
                if (!ini.Is_Present("BuildingBuildups",item.type))
                    art.Get_String(image,"Buildup","",build,sizeof(build));
            }
            if (*image) {
                if (match && colors && item.normal.load(section ? base : image,shadows,false,space,naming))
                    buildings = true;
                else std::fprintf(stderr,"ra2: cannot load %s building in TRIALART.INI, using sprite\n",item.type);
            }
            if (*build) {
                if (match && colors && item.construction.load(build,shadows,true,space,
                    ini.Is_Present("BuildingBuildups",item.type) ? Naming::plain : naming))
                    buildings = true;
                else std::fprintf(stderr,"ra2: cannot load %s buildup in TRIALART.INI, using sprite\n",item.type);
            }
        }
        for (auto& item : bank->infantry) {
            char graphic[80]{};
            ini.Get_String("InfantryImages",item.type,"",graphic,sizeof(graphic));
            if (!*graphic) continue;
            if (has_unit && item.load(graphic,art,ini,space)) infantry = true;
            else std::fprintf(stderr,"ra2: cannot load %s infantry in TRIALART.INI, using sprite\n",item.type);
        }
    }
    if (ini.Is_Present("Cameos")) {
        bank->colors = drawer(target,"CAMEO.PAL");
        for (auto& item : bank->icons) {
            char name[80]{};
            ini.Get_String("Cameos",item.type,"",name,sizeof(name));
            if (!*name) continue;
            if (item.load(name,bank->colors.get())) icons = true;
            else std::fprintf(stderr,"ra2: cannot load %s cameo in TRIALART.INI, using default\n",item.type);
        }
    }
    if (!buildings && !infantry && !icons) return;
    impl = std::move(bank);
    Impl::installed = impl.get();
    if (buildings) building_frame = &Impl::frame;
    if (infantry) infantry_frame = &Impl::body;
    if (icons) find_cameo = &Impl::icon;
}

TrialArt::~TrialArt()
{
    if (!impl) return;
    building_frame = nullptr;
    infantry_frame = nullptr;
    find_cameo = nullptr;
    Impl::installed = nullptr;
}

void TrialArt::report() const
{
    if (!impl) return;
    for (const auto& item : impl->buildings) {
        for (const auto* sheet : {&item.normal,&item.construction})
            if (sheet->count)
                std::printf("ra2: %s %s %s, frames %d, shadows %d, draws %u\n",item.type,
                    sheet == &item.normal ? "building" : "buildup",sheet->name.c_str(),
                    sheet->count,sheet->shadow,sheet->draws);
    }
    for (const auto& item : impl->infantry) {
        if (item.frames)
            std::printf("ra2: %s infantry %s, frames %d, shadows %d, draws %u, directions %d, walking %u\n",
                item.type,item.name.c_str(),item.frames,item.shadow,item.draws,
                int(std::count(item.directions.begin(),item.directions.end(),true)),item.walk);
    }
    for (const auto& item : impl->icons)
        if (item.view.shape) std::printf("ra2: %s cameo, draws %u\n",item.type,item.draws);
}
} // namespace ra2::objects
