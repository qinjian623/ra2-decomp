// SPDX-License-Identifier: GPL-3.0-or-later
#include "vehicle.h"
#include <array>
#include <cstdio>
#include <cstring>
#include <optional>
#include <strings.h>
#include <string>
#include "always.h"
#include "geometry.h"
#include "globals.h"
#include "_surface.h"
#include "_palette.h"
#include "dsurface.h"
#include "ccini.h"
#include "house.h"
#include "unit.h"
#include "unittype.h"
#include "scheme.h"
#include "convert.h"
#include "model_colors.h"
#include "vehicle_art.h"
#include "../objects/sprite.h"
#include "../objects/house_paint.h"

namespace ra2::voxel {
namespace {
bool part(VoxelDataStruct& output, const std::string& name)
{
    CCFileClass geometry((name + ".VXL").c_str()), frames((name + ".HVA").c_str());
    if (!geometry.Is_Available() || !frames.Is_Available()) return false;
    auto voxels = std::make_unique<VoxelLibrary>();
    auto motion = std::make_unique<MotionLibrary>();
    if (!voxels->Read_File(geometry) || !motion->Read_File(frames) ||
        !voxels->Get_Layer_Count() || !motion->Get_Frame_Count() ||
        unsigned(motion->Get_Layer_Count()) != voxels->Get_Layer_Count()) return false;
    motion->Scale(voxels->Get_Layer_Info(0,0).Scale);
    output.VoxLib = voxels.release();
    output.MotLib = motion.release();
    return true;
}

// VoxelDataStruct owns both pointers. Keep the entries in place for
// the lifetime of the trial, across restarts, saves and campaign chapters.
struct Entry {
    const char* type;
    std::string name;
    VoxelDataStruct body, turret, barrel;
    objects::HousePaint paint;
    Lookup light{};
    unsigned draws = 0;

    bool load(const char* stem, bool attachments = true)
    {
        if (!objects::valid_stem(stem) || !part(body,stem)) return false;
        CCFileClass geometry((std::string(stem) + ".VXL").c_str());
        const char* vpl = CCFileClass("VOXELS.VPL").Is_Available() ? "VOXELS.VPL" : nullptr;
        const char* pal = CCFileClass("UNITTEM.PAL").Is_Available() ? "UNITTEM.PAL" : nullptr;
        if (!load_colors(geometry,vpl,pal,paint.palette,light)) return false;
        name = stem;
        if (attachments && part(turret,name + "TUR")) part(barrel,name + "BARL");
        return true;
    }
};

// Unit_Draw_Voxel assembles the hull and attachments on an 8-bit surface.
// Its indices refer to the model palette. Matching them against repeated
// colours in the trial's terrain palette would turn many of them into zero.
struct IndexDrawer final : ConvertClass {
    explicit IndexDrawer(Surface& target) : ConvertClass(GamePalette,GamePalette,target,1,true)
    {
        auto* indices = static_cast<unsigned char*>(Translator);
        for (int i = 0; i < 256; ++i) indices[i] = static_cast<unsigned char>(i);
    }
};

// Restore the shared lighting table and composite drawer after each object.
struct VehicleDraw {
    Lookup saved;
    VehicleParts parts;
    ConvertClass* previous = nullptr;
    VehicleDraw(Entry& model, ConvertClass* colors, IndexDrawer* composite = nullptr)
        : parts{model.body,model.turret,model.barrel,colors}
    {
        if (composite) {
            previous = EightBitDrawer;
            EightBitDrawer = composite;
        }
        std::memcpy(saved,VoxelPaletteTranslateTable,sizeof(saved));
        std::memcpy(VoxelPaletteTranslateTable,model.light,sizeof(saved));
        current_parts = &parts;
    }
    ~VehicleDraw()
    {
        current_parts = nullptr;
        if (previous) EightBitDrawer = previous;
        std::memcpy(VoxelPaletteTranslateTable,saved,sizeof(saved));
    }
};
} // namespace

ModelProbe probe_model(const char* stem, bool aircraft)
{
    // Keep the decoded VXL/HVA data local to this call, without installing
    // the trial's drawing callbacks or changing the shared lighting table.
    Entry image{};
    if (!stem || !image.load(stem, !aircraft)) return {};
    return {true, image.turret.VoxLib != nullptr, image.barrel.VoxLib != nullptr};
}

struct Vehicles::Impl {
    std::array<Entry,5> models{{{"Probe"},{"Collector"},{"Constructor"},{"Launch"},{"Ferry"}}};
    std::unique_ptr<IndexDrawer> composite;
    Entry aircraft{"Kite"};
    std::optional<VehicleDraw> flight;
    static inline Impl* installed = nullptr;

    static void select(AircraftDraw& view, const HouseClass& house, const char* type)
    {
        auto& image = installed->aircraft;
        if (current_parts || strcasecmp(type,image.type)) return;
        auto* paint = image.paint.colors(house);
        if (!paint) return;
        installed->flight.emplace(image,paint);
        view.parts = current_parts;
        view.finish = [] { installed->flight.reset(); };
        ++image.draws;
    }

    static bool draw(UnitClass& unit, const UnitTypeClass& type, const Point2D& at, const Rect& clip, int light)
    {
        if (current_parts || !unit.House || !EightBitDrawer ||
            !EightBitSurface || EightBitSurface->Bytes_Per_Pixel() != 1) return false;
        for (auto& image : installed->models) {
            if (image.name.empty() || strcasecmp(type.IniName,image.type)) continue;
            auto* paint = image.paint.colors(*unit.House);
            if (!paint) return false;
            if (!installed->composite) installed->composite = std::make_unique<IndexDrawer>(*EightBitSurface);
            VehicleDraw view(image,paint,installed->composite.get());
            unit.Unit_Draw_Voxel(at,clip,light,0);
            ++image.draws;
            return true;
        }
        return false;
    }
};

Vehicles::Vehicles(const CCINIClass& ini)
{
    if (draw_vehicle) return;
    auto bank = std::make_unique<Impl>();
    bool any = false;
    for (auto& image : bank->models) {
        char stem[80]{};
        ini.Get_String("VehicleModels",image.type,"",stem,sizeof(stem));
        if (!*stem) continue;
        if (image.load(stem)) any = true;
        else std::fprintf(stderr,"ra2: cannot load %s model in TRIALART.INI, using sprite\n",image.type);
    }
    char stem[80]{};
    ini.Get_String("AircraftModels",bank->aircraft.type,"",stem,sizeof(stem));
    if (*stem) {
        if (bank->aircraft.load(stem,false)) any = true;
        else std::fprintf(stderr,"ra2: cannot load Kite model in TRIALART.INI, using trial aircraft\n");
    }
    if (!any) return;
    impl = std::move(bank);
    Impl::installed = impl.get();
    draw_vehicle = &Impl::draw;
    if (!impl->aircraft.name.empty()) select_aircraft = &Impl::select;
}

Vehicles::~Vehicles()
{
    if (impl) {
        select_aircraft = nullptr;
        draw_vehicle = nullptr;
        Impl::installed = nullptr;
    }
}

void Vehicles::report() const
{
    if (!impl) return;
    const auto& plane = impl->aircraft;
    if (!plane.name.empty())
        std::printf("ra2: %s model %s, draws %u\n",plane.type,plane.name.c_str(),plane.draws);
    for (const auto& image : impl->models) {
        if (!image.name.empty())
            std::printf("ra2: %s model %s, turret %d, barrel %d, draws %u\n",image.type,image.name.c_str(),
                        image.turret.VoxLib != nullptr,image.barrel.VoxLib != nullptr,image.draws);
    }
}
} // namespace ra2::voxel
