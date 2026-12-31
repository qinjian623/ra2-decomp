// SPDX-License-Identifier: GPL-3.0-or-later
#include "objects.h"
#include "../../native/landscape.h"
#include "../tiles/tiles.h"
#include "../voxel/model.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>

#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_convert.h"
#include "_infantr.h"
#include "_rect.h"
#include "_rules.h"
#include "_surface.h"
#include "_theater.h"
#include "abuffer.h"
#include "airctype.h"
#include "animtype.h"
#include "builtype.h"
#include "ccfile.h"
#include "ccini.h"
#include "convert.h"
#include "draw.h"
#include "dsurface.h"
#include "facing.h"
#include "goptions.h"
#include "infantry.h"
#include "infatype.h"
#include "msanim.h"
#include "overlay.h"
#include "overtype.h"
#include "rules.h"
#include "scheme.h"
#include "smudtype.h"
#include "stimer.h"
#include "terrtype.h"
#include "unittype.h"
#include "zbuffer.h"

#include "sprite.h"

namespace ra2::objects {
namespace {
using game::MapObject;
using game::MapTile;

bool in_grid(game::MapPoint p)
{
    return p.x >= 0 && p.y >= 0 && p.x < MAP_CELL_W && p.y < MAP_CELL_H;
}

bool bridge(int overlay)
{
    return overlay == OVERLAY_BRIDGE1 || overlay == OVERLAY_BRIDGE2 ||
           overlay == OVERLAY_BRIDGEHEAD21 || overlay == OVERLAY_BRIDGEHEAD22;
}

struct Drawing {
    Surface* previous = LogicalSurface;
    ConvertClass* terrain = TerrainDrawer;
    ABuffer* alpha = AlphaBuffer;
    ZBuffer* z = DepthBuffer;
    Rect tactical = TacticalRect;
    explicit Drawing(Surface& target)
    {
        LogicalSurface = &target;
        TacticalRect = target.Get_Rect();
        AlphaBuffer = nullptr;
        DepthBuffer = nullptr;
    }
    ~Drawing()
    {
        TacticalRect = tactical;
        LogicalSurface = previous;
        TerrainDrawer = terrain;
        AlphaBuffer = alpha;
        DepthBuffer = z;
    }
};

// Keep the game clock and RNG untouched. A tick identifies a frame, even
// when rendering skips ticks or a running game restores an earlier save.
struct Cycle {
    int first = 0, end = 1, loop = 0, stop = 1, delay = 0, repeats = 1;
    bool reverse = false, ping_pong = false;

    bool animated() const { return delay > 0 && end > first + 1; }
    int at(unsigned tick) const
    {
        const int length = end - first;
        if (!animated()) return reverse ? end - 1 : first;
        unsigned stage = tick / delay;
        if (ping_pong) {
            const int period = 2*(length-1);
            int step = stage % period;
            int distance = std::min(step,period-step);
            return reverse ? end-1-distance : first+distance;
        }
        int start = reverse ? end-stop : loop-first;
        int count = stop-loop;
        if (stage >= unsigned(start)) {
            const auto loops = (stage-start)/count;
            if (repeats < 0 || loops < unsigned(repeats))
                stage = start + (stage-start)%count;
            else stage -= (repeats-1)*count;
        }
        if (stage >= unsigned(length)) return -1;
        return reverse ? end-1-int(stage) : first+int(stage);
    }
};

struct Animation {
    Sprite image;
    ConvertClass* colors = nullptr;
    Cycle cycle;
    int shadow = 0, y = 0;

    void timing(CCINIClass& art, const char* name)
    {
        // Use AnimTypeClass to interpret the original frame rate, shadow
        // count and offsets. Do not instantiate sounds, weapons or Next
        // animations while inspecting the map.
        CCINIClass fields;
        fields.Put_Int(name,"Start",0);
        for (auto* key : {"Rate","Start","End","LoopStart","LoopEnd","LoopCount",
                          "Normalized","PingPong","Reverse","Shadow","YDrawOffset"}) {
            char value[32];
            if (art.Get_String(name,key,"",value,sizeof(value))) fields.Put_String(name,key,value);
        }
        AnimTypeClass type(name);
        type.DemandLoad = true;
        type.End = type.LoopEnd = int(image.checked.size());
        type.Read_INI(fields);
        int size = int(image.checked.size());
        if (type.Shadow && size%2 == 0) size = shadow = size/2;
        y = type.YDrawOffset;
        cycle.first = std::clamp(type.Start,0,size-1);
        cycle.end = type.End > cycle.first && type.End <= size ? type.End : size;
        cycle.loop = std::clamp(type.LoopStart,cycle.first,cycle.end-1);
        cycle.stop = type.LoopEnd > cycle.loop && type.LoopEnd <= cycle.end ? type.LoopEnd : cycle.end;
        cycle.repeats = type.LoopCount < 0 || type.LoopCount >= 255 ? -1 : std::max(1,type.LoopCount);
        cycle.delay = type.Normalized ? Options.Normalize_Delay(type.Rate) : type.Rate;
        cycle.reverse = type.Reverse;
        cycle.ping_pong = type.PingPong;
    }
};

struct Attachment {
    Animation* animation;
    Point2D offset;
    bool behind;
};

struct Sequence {
    int start = 0, frames = 1, stride = 0;
    int at(int direction, unsigned stage) const
    {
        return start + direction * stride + int(stage % frames);
    }
};

struct Movement {
    bool human = false, buffer = false;
    int idle_rate = 0, walk_rate = 1;
    float turret_offset = 0;
    Sequence ready, walk;
};

struct Art {
    Sprite image, bib;
    ConvertClass* colors = nullptr;
    std::unique_ptr<Movement> mobile;
    Cycle cycle;
    std::unique_ptr<voxel::Model> body, turret, barrel;
    Point2D offset{0,0};
    int depth = 0;
    bool ground = false, shadow = false;
    std::array<std::vector<Attachment>,2> extras;
};

struct Item {
    Art* art;
    int x, y, order;
    int frame, bib;
    Point2D shadow_offset{0,0};
    bool damaged = false;
    unsigned facing = 0;
    ConvertClass* owner_colors = nullptr;
    std::size_t source = 0;
};

// The type constructors register themselves in the original global lists.
// Only use empty lists and discard borrowed ImageData before destroying types.
template<class T> void release(DynamicVectorClass<T*>& types)
{
    while (types.Count()) {
        auto* type = types[types.Count()-1];
        type->ImageData = nullptr;
        delete type;
    }
}
} // namespace

struct Renderer::Impl {
    Surface& target;
    Rect clip;
    TheaterType theater;
    CCINIClass rules, art;
    PaletteClass unit_palette;
    std::unique_ptr<ConvertClass> iso, unit, terrain, anim;
    std::unordered_map<std::string,std::unique_ptr<ConvertClass>> schemes;
    std::unordered_map<std::string,Art> images;
    std::unordered_map<std::string,Animation> animations;
    std::vector<Item> items;
    std::vector<Item*> mobiles;
    std::vector<bool> overlays;
    std::vector<int> resources;
    double damaged = 0.5;
    bool owns_types = false, animated = false;

    Impl(Surface& target, Rect clip, TheaterType theater) : target(target), clip(clip), theater(theater) {}
    ~Impl() { release_types(); }
    void release_types()
    {
        if (owns_types) {
            release(AircraftTypes);
            release(InfantryTypes);
            release(UnitTypes);
            release(SmudgeTypes);
            release(BuildingTypes);
            release(TerrainTypes);
            release(OverlayTypes);
            owns_types = false;
        }
    }

    ConvertClass* scheme(const MapObject& object)
    {
        if (!unit || object.owner.empty()) return nullptr;
        char color[32];
        auto* name = object.owner_color.c_str();
        if (!*name) {
            if (!rules.Get_String(object.owner.c_str(),"Color","",color,sizeof(color))) return nullptr;
            name = color;
        }
        if (!rules.Is_Present("Colors",name)) return nullptr;
        auto hsv = rules.Get_HSVClass("Colors",name,HSVClass(0,0,0));
        auto [it,first] = schemes.try_emplace(name);
        if (first) it->second.reset(Build_Converter(hsv,unit_palette,unit_palette,target,nullptr));
        return it->second.get();
    }

    std::unique_ptr<voxel::Model> model(const std::string& stem)
    {
        if (!valid_stem(stem.c_str())) return {};
        auto vxl = stem+".VXL", hva = stem+".HVA";
        auto palette = std::string("UNIT")+Theaters[theater].Suffix+".PAL";
        auto asset = std::make_unique<voxel::Model>(vxl.c_str(),hva.c_str(),"VOXELS.VPL",
                                                    unit ? palette.c_str() : nullptr);
        if (!asset->valid()) return {};
        return asset;
    }

    void mobile(Art& entry, TechnoTypeClass& type)
    {
        const char* graphic = type.Graphic_Name();
        entry.mobile = std::make_unique<Movement>();
        auto& motion = *entry.mobile;
        type.IsVoxel = art.Get_Bool(graphic,"Voxel",false);
        type.IsTurretEquipped = rules.Get_Bool(type.Name(),"Turret",false);
        type.NoShadow = rules.Get_Bool(type.Name(),"NoShadow",false);
        type.UseBuffer = art.Get_Bool(type.Name(),"UseBuffer",art.Get_Bool(graphic,"UseBuffer",false));
        type.TurretOffset = art.Get_Int(graphic,"TurretOffset",0);
        type.IdleRate = std::max(0,rules.Get_Int(type.Name(),"IdleRate",type.IdleRate));
        type.WalkRate = std::max(1,rules.Get_Int(type.Name(),"WalkRate",type.WalkRate));
        motion.idle_rate = type.IdleRate;
        motion.walk_rate = type.WalkRate;
        motion.buffer = type.UseBuffer;
        motion.turret_offset = type.TurretOffset * PIXELS_PER_LEPTON;
        entry.shadow = !type.NoShadow;
        if (type.IsVoxel) {
            entry.body = model(graphic);
            if (entry.body && entry.body->frames() > 1 && motion.idle_rate) animated = true;
            if (entry.body && type.IsTurretEquipped) {
                entry.turret = model(std::string(graphic)+"TUR");
                entry.barrel = model(std::string(graphic)+"BARL");
            }
        } else if (auto* soldier = dynamic_cast<InfantryTypeClass*>(&type)) {
            motion.human = true;
            char seq[32], fields[48];
            if (!art.Get_String(graphic,"Sequence","",seq,sizeof(seq))) return;
            auto read = [&](const char* key, DoType action, Sequence& output) {
                if (!art.Get_String(seq,key,"",fields,sizeof(fields))) return;
                auto& data = soldier->DoControls[action];
                if (std::sscanf(fields,"%6d,%6d,%6d",&data.Frame,&data.Count,&data.Jump) < 2) return;
                if (data.Frame < 0 || data.Count <= 0) return;
                output = {data.Frame,data.Count,std::max(0,data.Jump)};
            };
            read("Ready",DO_STAND_READY,motion.ready);
            motion.walk = motion.ready;
            read("Walk",DO_WALK,motion.walk);
            // InfantryClass::MasterDoControls has a three tick walk.
            motion.walk_rate = 3;
        } else if (auto* vehicle = dynamic_cast<UnitTypeClass*>(&type)) {
            vehicle->WalkFrames = std::clamp(art.Get_Int(graphic,"WalkFrames",12),0,32767);
            bool fires = art.Get_Int(graphic,"FiringFrames",0) > 0;
            vehicle->StandingFrames = std::clamp(art.Get_Int(graphic,"StandingFrames",fires ? 1 : 0),0,32767);
            vehicle->Facings = std::clamp(art.Get_Int(graphic,"Facings",fires || type.IsTurretEquipped ? 8 : 1),1,32);
            vehicle->StartWalkFrame = art.Get_Int(graphic,"StartWalkFrame",0);
            vehicle->StartStandFrame = art.Get_Int(graphic,"StartStandFrame",vehicle->Facings * vehicle->WalkFrames);
            auto sequence = [&](int start, int count) {
                return Sequence{std::clamp(start,0,32767),std::max(1,count),
                                vehicle->Facings == FACING_COUNT ? count : 0};
            };
            motion.walk = sequence(vehicle->StartWalkFrame,vehicle->WalkFrames);
            motion.ready = vehicle->StandingFrames && !motion.idle_rate
                ? sequence(vehicle->StartStandFrame,vehicle->StandingFrames) : motion.walk;
        }
        if (motion.idle_rate && motion.ready.frames > 1) animated = true;
    }

    // Active and idle animations have independent clocks and use the
    // offsets selected by BuildingClass::Create_Anim().
    void attachments(Art& entry, BuildingTypeClass& building)
    {
        static constexpr struct { int slot; const char* key; } parts[] = {
            {BANIM_IDLE,"IdleAnim"}, {BANIM_ACTIVE_ONE,"ActiveAnim"},
            {BANIM_ACTIVE_TWO,"ActiveAnimTwo"}, {BANIM_ACTIVE_THREE,"ActiveAnimThree"},
            {BANIM_ACTIVE_FOUR,"ActiveAnimFour"}
        };
        const char* graphic = building.Graphic_Name();
        for (auto [slot,key] : parts) {
            auto& data = building.AnimData[slot];
            std::string field(key);
            art.Get_String(graphic,key,"",data.Anim,sizeof(data.Anim));
            art.Get_String(graphic,(field+"Damaged").c_str(),data.Anim,data.AnimDamaged,sizeof(data.AnimDamaged));
            if (!*data.Anim && !*data.AnimDamaged) continue;
            data.Location.X = art.Get_Int(graphic,(field+"X").c_str(),0);
            data.Location.Y = art.Get_Int(graphic,(field+"Y").c_str(),0);
            data.YSort = art.Get_Int(graphic,(field+"YSort").c_str(),0);
            for (int damage = 0; damage <= 1; ++damage) {
                const char* name = damage ? data.AnimDamaged : data.Anim;
                if (!*name) continue;
                auto [it,first] = animations.try_emplace(name);
                auto& effect = it->second;
                if (first) {
                    char image[32];
                    art.Get_String(name,"Image",name,image,sizeof(image));
                    auto& sprite = effect.image;
                    if (!sprite.load(image,theater,art.Get_Bool(name,"Theater",false),
                                     art.Get_Bool(name,"NewTheater",false))) continue;
                    effect.timing(art,name);
                    effect.colors = art.Get_Bool(name,"AltPalette",false) ? unit.get() : anim.get();
                    if (effect.colors && effect.cycle.animated()) animated = true;
                }
                if (effect.colors) {
                    auto offset = data.Location + Point2D(0,effect.y);
                    entry.extras[damage].push_back({&effect,offset,data.YSort < 0});
                }
            }
        }
    }

    Art* prepare(ObjectTypeClass& type)
    {
        auto [it, inserted] = images.try_emplace(std::to_string(type.Fetch_RTTI()) + "/" + type.Name());
        auto& entry = it->second;
        if (!inserted) return entry.colors || entry.body ? &entry : nullptr;
        const char* id = type.Name();
        char graphic[25], image[32];
        rules.Get_String(id,"Image",id,graphic,sizeof(graphic));
        type.GraphicName = graphic;
        type.IsTheater = art.Get_Bool(graphic,"Theater",false);
        type.IsNewTheater = art.Get_Bool(graphic,"NewTheater",false);
        art.Get_String(graphic,"Image",graphic,image,sizeof(image));
        auto* colors = iso.get();
        if (auto* overlay = dynamic_cast<OverlayTypeClass*>(&type)) {
            overlay->IsCrate = rules.Get_Bool(id,"Crate",false);
            overlay->IsWall = rules.Get_Bool(id,"Wall",false);
            overlay->IsTiberium = rules.Get_Bool(id,"Tiberium",false);
            overlay->IsDrawFlat = rules.Get_Bool(id,"DrawFlat",true);
            overlay->Land = rules.Get_LandType(id,"Land",overlay->Land);
            entry.offset = Overlay_Draw_Offset(overlay->HeapID);
            entry.ground = overlay->IsDrawFlat || overlay->IsTiberium;
            entry.shadow = !entry.ground;
            if (overlay->IsWall) colors = unit.get();
            else if (overlay->IsTiberium) colors = terrain.get();
        } else if (auto* tree = dynamic_cast<TerrainTypeClass*>(&type)) {
            tree->Foundation = art.Get_BSizeType(graphic,"Foundation",BSIZE_FIRST);
            tree->IsTiberiumSpawn = rules.Get_Bool(id,"SpawnsTiberium",false);
            tree->IsAnimated = rules.Get_Bool(id,"IsAnimated",false);
            tree->AnimationRate = rules.Get_Int(id,"AnimationRate",0);
            tree->AnimationProbability = rules.Get_Float(id,"AnimationProbability",0);
            if (tree->IsAnimated && tree->AnimationRate > 0 && tree->AnimationProbability > 0)
                entry.cycle.delay = tree->AnimationRate;
            if (tree->IsTiberiumSpawn) entry.offset.Y -= 16;
            entry.shadow = true;
        } else if (auto* building = dynamic_cast<BuildingTypeClass*>(&type)) {
            building->IsInvisibleInGame = rules.Get_Bool(id,"InvisibleInGame",false);
            if (building->IsInvisibleInGame) return nullptr;
            building->Size = art.Get_BSizeType(graphic,"Foundation",BSIZE_FIRST);
            building->IsTerrainPalette = art.Get_Bool(graphic,"TerrainPalette",false);
            colors = building->IsTerrainPalette ? iso.get() : unit.get();
            // BuildingClass::Render_Coord subtracts a half cell on both axes.
            entry.offset.Y -= 15;
            entry.depth = building->Width() + building->Height() - 2;
            entry.shadow = !rules.Get_Bool(id,"NoShadow",false);
            type.IsNewTheater = true;
            char bib[32];
            if (art.Get_String(graphic,"BibShape","",bib,sizeof(bib)))
                entry.bib.load(bib,theater,false,true);
            attachments(entry,*building);
        } else if (auto* techno = dynamic_cast<TechnoTypeClass*>(&type)) {
            mobile(entry,*techno);
            if (type.IsVoxel) return entry.body ? &entry : nullptr;
            colors = unit.get();
            if (theater == THEATER_SNOW && rules.Get_Bool(id,"AlternateArcticArt",false) &&
                std::strlen(image)+1 < sizeof(image)) std::strcat(image,"A");
        } else {
            entry.ground = true; // Smudge
        }
        if (!colors || !entry.image.load(image,theater,type.IsTheater,type.IsNewTheater)) return nullptr;
        if (entry.cycle.delay) {
            int size = int(entry.image.checked.size());
            entry.cycle.end = entry.cycle.stop = entry.shadow && size%2 == 0 ? size/2 : size;
            entry.cycle.repeats = -1;
            if (entry.cycle.animated()) animated = true;
        }
        entry.colors = colors;
        type.ImageData = entry.image.data.data();
        return &entry;
    }

    void add(Art& a, const MapTile& cell, int frame)
    {
        auto p = tiles::project(cell.pos.x,cell.pos.y,cell.height);
        int bib = a.bib.frame(frame) ? frame : (a.bib.frame(0) ? 0 : -1);
        items.push_back({&a,p.x+a.offset.X,p.y+a.offset.Y,
                         cell.pos.x+cell.pos.y+a.depth,frame,bib});
    }

    void place_mobile(Art& sprite, const MapTile& cell, const MapObject& object, std::size_t source)
    {
        Point2D offset(0,0);
        if (sprite.mobile->human) {
            if (unsigned(object.subcell) >= ARRAY_SIZE(StoppingCoordAbs)) return;
            const auto& stop = StoppingCoordAbs[object.subcell];
            auto p = tiles::project(stop.X - CELL_LEPTON_W/2,stop.Y - CELL_LEPTON_H/2);
            offset = Point2D(p.x / CELL_LEPTON_W,p.y / CELL_LEPTON_H);
        }
        add(sprite,cell,0);
        auto& item = items.back();
        item.facing = object.facing;
        item.source = source;
        item.owner_colors = scheme(object);
        item.x += offset.X;
        item.y += offset.Y;
        if (object.on_bridge) item.y -= BRIDGE_CELL_HEIGHT * 15;
    }

    void read_resources()
    {
        // TiberiumClass::Read_INI also initializes house colors and debris
        // animations. A static map only uses the Image-to-overlay selection.
        const char* list = "Tiberiums";
        for (int i=0; i<rules.Entry_Count(list); ++i) {
            char name[25];
            if (!rules.Get_String(list,rules.Get_Entry(list,i),"",name,sizeof(name))) continue;
            switch (rules.Get_Int(name,"Image",-1)) {
                case -1: break;
                case 2: resources.push_back(OVERLAY_LARGE_TIBERIUM01); break;
                case 3: resources.push_back(OVERLAY_TIBERIUM2_01); break;
                case 4: resources.push_back(OVERLAY_TIBERIUM3_01); break;
                default: resources.push_back(OVERLAY_TIBERIUM01); break;
            }
        }
    }

    void overlay(const MapTile& cell, tiles::Renderer* tileset)
    {
        int id = cell.overlay;
        if (id < 0 || id >= OverlayTypes.Count() || id >= 255) return;
        auto* original = OverlayTypes[id];
        auto* selected = original;
        if (rules.Get_Bool(original->Name(),"Tiberium",false)) {
            for (int base : resources) {
                const bool slopes = base != OVERLAY_LARGE_TIBERIUM01;
                if (id < base || id >= base + (slopes ? 20 : 12)) continue;
                const int ramp = slopes && tileset ? tileset->ramp(cell.tile,cell.subtile) : 0;
                const int pattern = cell.pos.x * cell.pos.y;
                const int variant = base + (ramp >= 1 && ramp <= 4 ?
                    12 + 2*(ramp-1) + pattern%2 : pattern%12);
                if (variant < OverlayTypes.Count()) selected = OverlayTypes[variant];
                break;
            }
        }
        auto* sprite = prepare(*selected);
        if (!sprite && selected != original) sprite = prepare(*(selected = original));
        if (!sprite) return;
        int frame = selected->IsCrate ? 0 : cell.overlay_data;
        // CellClass::Draw_Overlay varies intact bridge spans on a 4x4 grid.
        if (bridge(id) && (frame == OVERLAYDATA_BRIDGE_EW_FULL1 || frame == OVERLAYDATA_BRIDGE_NS_FULL1)) {
            static constexpr int variant[16] = {0,1,2,3,3,2,1,0,2,3,0,1,1,0,3,2};
            int index = (cell.pos.x & 3) | ((cell.pos.y & 3) << 2);
            frame += variant[index];
        }
        if (!sprite->image.frame(frame)) return;
        overlays[cell.pos.y*MAP_CELL_W + cell.pos.x] = true;
        add(*sprite,cell,frame);
        auto& item = items.back();
        if (bridge(id)) {
            item.y -= 16;
            if (frame >= OVERLAYDATA_BRIDGE_NS_FULL1 && frame <= OVERLAYDATA_BRIDGE_NS_END2) {
                item.y -= 15;
                item.shadow_offset = Point2D(-15,7);
            }
        }
    }

    bool init(const game::Landscape& map, tiles::Renderer* tileset)
    {
        if (Rule || Scen || GameActive || OverlayTypes.Count() || TerrainTypes.Count() ||
            AircraftTypes.Count() || InfantryTypes.Count() || UnitTypes.Count() ||
            BuildingTypes.Count() || SmudgeTypes.Count() || (!map.overlays && map.objects.empty()) ||
            !read_ini(rules,"RULESMD.INI","RULES.INI")) return false;
        read_ini(art,"ARTMD.INI","ART.INI");
        auto& info = Theaters[theater];
        iso = drawer(target,std::string("ISO")+info.Suffix+".PAL");
        unit = drawer(target,std::string("UNIT")+info.Suffix+".PAL",&unit_palette);
        terrain = drawer(target,std::string(info.Root)+".PAL");
        anim = drawer(target,"ANIM.PAL");
        owns_types = true;
        RulesClass types;
        types.Do_OverlayTypes(rules);
        types.Do_TerrainTypes(rules);
        types.Do_BuildingTypes(rules);
        types.Do_SmudgeTypes(rules);
        types.Do_VehicleTypes(rules);
        types.Do_InfantryTypes(rules);
        types.Do_AircraftTypes(rules);
        damaged = rules.Get_Float("AudioVisual","ConditionYellow",types.ConditionYellow);
        read_resources();
        std::vector<const MapTile*> cells(MAP_CELL_TOTAL);
        overlays.resize(MAP_CELL_TOTAL);
        for (auto& cell : map.tiles) {
            if (!in_grid(cell.pos)) continue;
            cells[cell.pos.y*MAP_CELL_W+cell.pos.x] = &cell;
            if (cell.overlay >= 0) overlay(cell,tileset);
        }
        for (auto& object : map.objects) {
            if (!in_grid(object.pos)) continue;
            auto* cell = cells[object.pos.y*MAP_CELL_W+object.pos.x];
            if (!cell) continue;
            auto* name = object.type.c_str();
            ObjectTypeClass* type = nullptr;
            switch (object.kind) {
                case MapObject::terrain:
                    if (auto i = TerrainTypeClass::From_Name(name); i != TERRAIN_NONE) type = TerrainTypes[i];
                    break;
                case MapObject::smudge:
                    if (auto i = SmudgeTypeClass::From_Name(name); i != SMUDGE_NONE) type = SmudgeTypes[i];
                    break;
                case MapObject::structure:
                    if (auto i = BuildingTypeClass::From_Name(name); i != STRUCT_NONE) type = BuildingTypes[i];
                    break;
                case MapObject::unit:
                    if (auto i = UnitTypeClass::From_Name(name); i != UNIT_NONE) type = UnitTypes[i];
                    break;
                case MapObject::infantry:
                    if (auto i = InfantryTypeClass::From_Name(name); i != INFANTRY_NONE) type = InfantryTypes[i];
                    break;
                case MapObject::aircraft:
                    if (auto i = AircraftTypeClass::From_Name(name); i != AIRCRAFT_NONE) type = AircraftTypes[i];
                    break;
            }
            if (!type) continue;
            auto* sprite = prepare(*type);
            if (!sprite) continue;
            if (sprite->mobile) {
                place_mobile(*sprite,*cell,object,&object-map.objects.data());
                continue;
            }
            bool hurt = object.kind == MapObject::structure && object.strength <= damaged*256;
            int frame = hurt && sprite->image.checked.size() >= (sprite->shadow ? 4u : 2u) &&
                        sprite->image.frame(1) ? 1 : 0;
            if (sprite->image.frame(frame)) {
                add(*sprite,*cell,frame);
                items.back().damaged = hurt;
                items.back().owner_colors = scheme(object);
            }
        }
        std::stable_sort(items.begin(),items.end(),[](const Item& a, const Item& b) {
            if (a.art->ground != b.art->ground) return a.art->ground;
            return a.order < b.order;
        });
        release_types();
        mobiles.resize(map.objects.size());
        for (auto& item : items) if (item.art->mobile) mobiles[item.source] = &item;
        return !items.empty();
    }

    bool paint(const Item& item, int x, int y, const Pose& state)
    {
        auto& a = *item.art;
        Point2D pixel(x-clip.X,y-clip.Y);
        int frame = item.frame;
        if (a.mobile) {
            auto& movement = *a.mobile;
            DirType direction(Dir256((state.facing < 0 ? item.facing : state.facing) & 255));
            unsigned facing = direction.As_Dir32();
            // FootClass advances TotalFramesWalked only on ticks divisible
            // by IdleRate or WalkRate. A live game may provide the counter.
            int rate = state.moving ? movement.walk_rate : movement.idle_rate;
            unsigned stage = state.walked >= 0 ? unsigned(state.walked) : rate ? state.frame/rate : 0;
            if (a.body) {
                if (pixel.X < -256 || pixel.X > clip.Width+256 || pixel.Y < -256 || pixel.Y > clip.Height+256)
                    return false;
                voxel::Pose pose{stage,facing,a.shadow,movement.buffer};
                pose.drawer = item.owner_colors ? item.owner_colors : unit.get();
                auto draw_part = [&](voxel::Model& part) {
                    return part.draw_clipped(target,x,y,clip.X,clip.Y,clip.Width,clip.Height,pose);
                };
                if (!draw_part(*a.body)) return false;
                pose.shadow = false;
                pose.forward = movement.turret_offset;
                pose.frame = state.turret_frame;
                bool front = direction.As_Dir4() > 0 && direction.As_Dir4() < 3;
                if (a.barrel && !front) draw_part(*a.barrel);
                if (a.turret) draw_part(*a.turret);
                if (a.barrel && front) draw_part(*a.barrel);
                return true;
            }
            int index = movement.human ? InfantryClass::HumanShape[facing]
                                       : int(Facing_Add(direction.Round_To_8(),FACING_45));
            auto& sequence = state.moving ? movement.walk : movement.ready;
            frame = sequence.at(index,stage);
        } else if (a.cycle.animated()) {
            frame = a.cycle.at(state.frame);
        }
        auto* image = a.image.shape();
        int half_w = (image->Width + 1)/2, half_h = (image->Height + 1)/2;
        if (pixel.X + half_w <= 0 || pixel.X - half_w >= clip.Width ||
            pixel.Y + half_h <= 0 || pixel.Y - half_h >= clip.Height || !a.image.frame(frame)) return false;
        auto draw = [&](const Sprite& sprite, int index, ShapeFlags_Type flag,
                        Point2D offset = Point2D(0,0), ConvertClass* colors = nullptr) {
            if (!colors) colors = a.colors;
            if (colors == unit.get() && item.owner_colors) colors = item.owner_colors;
            Draw_Shape(target,*colors,reinterpret_cast<const ShapeSet*>(sprite.shape()),
                       index,pixel+offset,clip,ShapeFlags_Type(SHAPE_CENTER|SHAPE_WIN_REL|flag));
        };
        auto extras = [&](bool behind) {
            for (auto& part : a.extras[item.damaged]) {
                if (part.behind != behind) continue;
                auto& effect = *part.animation;
                int index = effect.cycle.at(state.frame);
                if (!effect.image.frame(index)) continue;
                if (effect.shadow && effect.image.frame(index+effect.shadow))
                    draw(effect.image,index+effect.shadow,SHAPE_DARKEN,part.offset,effect.colors);
                draw(effect.image,index,SHAPE_NORMAL,part.offset,effect.colors);
            }
        };
        if (a.shadow && image->Count%2 == 0 && a.image.frame(frame+image->Count/2))
            draw(a.image,frame+image->Count/2,SHAPE_DARKEN,item.shadow_offset);
        if (item.bib >= 0) draw(a.bib,item.bib,SHAPE_NORMAL);
        extras(true);
        draw(a.image,frame,SHAPE_NORMAL);
        extras(false);
        return true;
    }

    unsigned draw(int origin_x, int origin_y, unsigned frame, bool include_mobiles)
    {
        Drawing drawing(target);
        unsigned rendered = 0;
        for (auto& item : items) {
            if (item.art->mobile && !include_mobiles) continue;
            if (paint(item,origin_x+item.x,origin_y+item.y,Pose{frame})) ++rendered;
        }
        return rendered;
    }

};

Renderer::Renderer(Surface& target, const game::Landscape& map, int x, int y, int w, int h,
                   tiles::Renderer* tileset)
{
    if (target.Bytes_Per_Pixel() != 2 || DSurface::Get_Primary_Color_Mode() != COLORMODE_565 ||
        x < 0 || y < 0 || w < 1 || h < 1 || w > target.Get_Width()-x || h > target.Get_Height()-y) return;
    for (int i=0; i<THEATER_COUNT; ++i) {
        if (strcasecmp(map.theater.c_str(),Theaters[i].Name)) continue;
        auto view = std::make_unique<Impl>(target,Rect(x,y,w,h),TheaterType(i));
        if (view->init(map,tileset)) impl = std::move(view);
        break;
    }
}
Renderer::~Renderer() = default;
bool Renderer::valid() const { return bool(impl); }
bool Renderer::animated() const { return impl && impl->animated; }
bool Renderer::has_overlay(const MapTile& tile) const
{
    return impl && tile.overlay >= 0 && in_grid(tile.pos) &&
           impl->overlays[tile.pos.y*MAP_CELL_W + tile.pos.x];
}
unsigned Renderer::draw(int origin_x, int origin_y, unsigned frame, bool include_mobiles)
{
    return impl ? impl->draw(origin_x,origin_y,frame,include_mobiles) : 0;
}
bool Renderer::draw_mobile(std::size_t index, int x, int y, const Pose& pose)
{
    if (!impl || index >= impl->mobiles.size() || !impl->mobiles[index]) return false;
    Drawing drawing(impl->target);
    return impl->paint(*impl->mobiles[index],x,y,pose);
}
} // namespace ra2::objects
