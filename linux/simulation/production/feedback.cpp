// SPDX-License-Identifier: GPL-3.0-or-later
#include "feedback.h"
#include "../../audio/library.h"
#include <algorithm>
#include <climits>
#include <set>
#include <string>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_rect.h"
#include "_rules.h"
#include "_tactica.h"
#include "audattr.h"
#include "audioctl.h"
#include "builtype.h"
#include "ccfile.h"
#include "ccini.h"
#include "infantry.h"
#include "infatype.h"
#include "rules.h"
#include "tactical.h"
#include "unit.h"
#include "unittype.h"
#include "voc.h"
#include "vox.h"
#include "weapon.h"

void Audio_Stop_Events();
void Sound_Clear_Static();
void Sound_Service();
void __fastcall Set_Sounds_Enabled(bool enabled);
int Add_Speech_Hold();
void Remove_Speech_Hold();
void Set_EVA_Index(int index);
extern int EVAIndex;
extern int Audio_Static_Sound_Count;
extern AudioAttribs *AudioSoundAttribs, *AudioVoiceAttribs;

namespace ra2::simulation::production {
namespace {
using audio::Kind;
using audio::Library;
using Tiles = std::vector<encounter::Tile>;

struct Voice {
    TypeList<int> select, move, attack;
};

TechnoClass* actor(int id)
{
    for (int i=0; i<Technos.Count(); ++i) {
        auto* unit=Technos[i];
        if (unit->Fetch_ID()==id && !unit->IsInLimbo && unit->Strength>0) return unit;
    }
    return nullptr;
}

// Volume_At uses the original tactical camera, not the scaled Linux preview.
// Fit the same field into its native isometric pixel coordinates.
void camera(const Tiles& cells)
{
    if (cells.empty()) return;
    int left=INT_MAX, top=INT_MAX, right=INT_MIN, bottom=INT_MIN;
    for (const auto& tile : cells) {
        auto p=TacticalMap->Coord_To_Pixel_Absolute(Coord(Cell(tile.x,tile.y)));
        left=std::min(left,p.X);
        top=std::min(top,p.Y);
        right=std::max(right,p.X);
        bottom=std::max(bottom,p.Y);
    }
    TacticalMap->TacPixelX=left-30;
    TacticalMap->TacPixelY=top-15;
    TacticalRect.Width=right-left+60;
    TacticalRect.Height=bottom-top+30;
}
} // namespace

struct Feedback::Impl {
    Library& library;
    CCINIClass rules;
    std::set<std::string> sounds;
    Rect previous=TacticalRect;
    int eva=EVAIndex;
    bool muted=false, enabled=SoundsEnabled;
    std::string vehicle, infantry, miner;
    Voice troop, driver, harvester;
    AudioController reply{};
    TypeList<int> mining;

    Impl(Library& library, const char* car, const char* foot) : library(library)
    {
        reply.Init();
        // Set_*_Volume schedules an update. Apply it before the first channel
        // starts, even when loading the game and ordering in the same frame.
        AudioAttribsUpdate(AudioSoundAttribs);
        AudioAttribsUpdate(AudioVoiceAttribs);
        // The practice field has no faction. Prefer the default EVA voice,
        // or the first faction for which the local archive has valid WAVs.
        int side=3;
        for (const auto& entry : library.items()) {
            if (entry.kind==Kind::voice) side=std::min(side,entry.side);
            if (entry.kind==Kind::sound) sounds.insert(entry.name);
        }
        if (side<3) Set_EVA_Index(side);
        CCFileClass file("RULESMD.INI");
        if (sounds.empty() || !file.Is_Available(0) || file.Size()>32*1024*1024 ||
            !rules.Load(file,false)) return;
        vehicle=section("VehicleTypes","TestVehicle",car);
        infantry=section("InfantryTypes","TestInfantry",foot);
        miner=section("VehicleTypes","TestMiner",nullptr,true);
        voices(driver,vehicle);
        voices(troop,infantry);
        voices(harvester,miner);
        list(mining,miner,"VoiceHarvest");
    }

    std::string value(const char* section, const char* key)
    {
        char text[128]{};
        if (section && *section && key) rules.Get_String(section,key,"",text,sizeof(text));
        return text;
    }

    std::string section(const char* list, const char* local, const char* requested, bool mine=false)
    {
        if (requested && *requested && rules.Is_Present(requested)) return requested;
        if (rules.Is_Present(local)) return local;
        std::string fallback;
        for (int i=0; i<rules.Entry_Count(list); ++i) {
            const auto name=value(list,rules.Get_Entry(list,i));
            const auto* type=name.c_str();
            if (name.empty() || !rules.Is_Present(type) || rules.Get_Bool(type,"Naval",false) ||
                rules.Get_Bool(type,"Harvester",false)!=mine) continue;
            if (!value(type,"Primary").empty()) return name;
            if (fallback.empty() && (!value(type,"VoiceSelect").empty() ||
                (mine && !value(type,"VoiceHarvest").empty()))) fallback=name;
        }
        return fallback;
    }

    bool usable(int index) const
    {
        // A fire-and-forget event cannot stop an infinite sample.
        return index>=0 && index<VocArray.Count() && sounds.count(VocArray[index]->Name()) &&
               !VocArray[index]->Voc->Audio_Event_Type_Loops_Forever();
    }

    VocType sound(const char* section, const char* key)
    {
        if (!*section) return VOC_NONE;
        auto index=rules.Get_VocType(section,key,VOC_NONE);
        return usable(index) ? index : VOC_NONE;
    }

    void list(TypeList<int>& target, const std::string& section, const char* key)
    {
        target.Clear();
        if (section.empty()) return;
        auto entries=rules.Get_VocType_List(rules,section.c_str(),key,{});
        for (int i=0; i<entries.Count(); ++i)
            if (usable(entries[i])) target.Add(entries[i]);
    }

    void voices(Voice& voice, const std::string& name)
    {
        list(voice.select,name,"VoiceSelect");
        list(voice.move,name,"VoiceMove");
        list(voice.attack,name,"VoicePrimaryWeaponAttack");
        if (!voice.attack.Count()) list(voice.attack,name,"VoiceAttack");
    }

    void play(const TypeList<int>& choices)
    {
        // A repeated click should not mix a second copy of the same voice.
        if (!muted && choices.Count())
            VocClass::PlayGlobal(choices.Pick(Frame),1.f,AUDIO_PAN_CENTER,&reply);
    }

    void play(int id, TypeList<int> Voice::*line)
    {
        auto* unit=actor(id);
        if (!unit || unit->House!=PlayerPtr) return;
        if (unit->Fetch_RTTI()==RTTI_INFANTRY) play(troop.*line);
        if (unit->Fetch_RTTI()==RTTI_UNIT)
            play((static_cast<UnitClass*>(unit)->Class->Harvester ? harvester : driver).*line);
    }

    void configure()
    {
        auto setting=[&](const char* key){ return sound("AudioVisual",key); };
        Rule->GUIBuildSound=setting("GUIBuildSound");
        Rule->CreateUnitSound=setting("CreateUnitSound");
        Rule->CreateInfantrySound=setting("CreateInfantrySound");
        Rule->SellSound=setting("SellSound");
        Rule->Construction=setting("Construction");
        Rule->BuildingDieSound=setting("BuildingDieSound");
        for (int i=0; i<BuildingTypes.Count(); ++i) {
            auto* type=BuildingTypes[i];
            type->CreateSound=sound(type->Name(),"CreateSound");
            type->CreateUnitSound=sound(type->Name(),"CreateUnitSound");
            type->BuildupSound=sound(type->Name(),"BuildupSound");
        }
        auto bind=[&](TechnoTypeClass& type, const std::string& section) {
            type.CreateSound=sound(section.c_str(),"CreateSound");
            list(type.DieSound,section,"DieSound");
            list(type.VoiceDie,section,"VoiceDie");
        };
        bind(*InfantryTypes[0],infantry);
        bind(*UnitTypes[0],vehicle);
        if (UnitTypes.Count()>1) bind(*UnitTypes[1],miner);
        // Both test types use the same weapon. The engine plays Report at
        // the actual fire coordinate, including enemy and automatic fire.
        auto* weapon=UnitTypes[0]->Weapons[0].Weapon;
        if (!weapon) return;
        list(weapon->Sound,weapon->Name(),"Report");
        if (!weapon->Sound.Count()) list(weapon->Sound,value(vehicle.c_str(),"Primary"),"Report");
        if (!weapon->Sound.Count()) list(weapon->Sound,value(infantry.c_str(),"Primary"),"Report");
    }

    void stop()
    {
        reply.Stop();
        library.stop();
        if (Audio_Static_Sound_Count) Sound_Clear_Static();
        Audio_Stop_Events();
    }

    void resume()
    {
        if (!muted) return;
        stop();
        Set_Sounds_Enabled(enabled);
        Remove_Speech_Hold();
        muted=false;
    }

    ~Impl()
    {
        if (muted) resume();
        else stop();
        TacticalRect=previous;
        Set_EVA_Index(eva);
    }
};

Feedback::Feedback(const Tiles& cells, const char* vehicle, const char* infantry)
{
    auto* library=Library::current();
    if (!library || library->items().empty()) return;
    impl=std::make_unique<Impl>(*library,vehicle,infantry);
    attach(cells);
}

Feedback::~Feedback() = default;

void Feedback::silence()
{
    if (!impl || impl->muted) return;
    impl->stop();
    impl->enabled=SoundsEnabled;
    Set_Sounds_Enabled(false);
    Add_Speech_Hold();
    impl->muted=true;
}

void Feedback::attach(const Tiles& cells)
{
    if (!impl) return;
    impl->resume();
    if (!Rule || !TacticalMap || !UnitTypes.Count() || !InfantryTypes.Count() || impl->sounds.empty()) return;
    camera(cells);
    impl->configure();
}

void Feedback::viewport(int origin_x, int origin_y, int width, int height)
{
    if (!impl || impl->muted || !TacticalMap || impl->sounds.empty()) return;
    const auto zero=TacticalMap->Coord_To_Pixel_Absolute(Coord(Cell(0,0)));
    TacticalMap->TacPixelX=zero.X-origin_x;
    TacticalMap->TacPixelY=zero.Y-origin_y;
    TacticalRect.Width=width;
    TacticalRect.Height=height;
}

void Feedback::poll()
{
    if (!impl || impl->muted) return;
    impl->library.poll();
    if (Audio_Static_Sound_Count) Sound_Service();
}

void Feedback::order(Action action, Item item, bool busy)
{
    if (!impl || impl->muted) return;
    if (action==Action::order) {
        VocClass::PlayGlobal(Rule->GUIBuildSound,1.f,AUDIO_PAN_CENTER,nullptr);
        if (!busy) VoxClass::Play(item==Item::infantry ? "EVA_Training" : "EVA_Building");
    } else if (action==Action::suspend) VoxClass::Play("EVA_OnHold");
    else if (action==Action::cancel) VoxClass::Play("EVA_Canceled");
    else if (action==Action::harvest)
        impl->play(impl->mining.Count() ? impl->mining : impl->harvester.move);
}

void Feedback::changed(const State& state, Item previous, Outcome outcome)
{
    if (!impl || impl->muted) return;
    if (state.ready!=Item::none && state.ready!=previous) VoxClass::Play("EVA_ConstructionComplete");
    if (state.result!=outcome && state.finished()) {
        if (state.result==Outcome::victory) VoxClass::Play("EVA_MissionAccomplished");
        if (state.result==Outcome::defeat) VoxClass::Play("EVA_MissionFailed");
    }
}

void Feedback::select(int id) { if (impl) impl->play(id,&Voice::select); }
void Feedback::move(int id) { if (impl) impl->play(id,&Voice::move); }
void Feedback::attack(int id) { if (impl) impl->play(id,&Voice::attack); }
void Feedback::move(encounter::Side side)
{
    if (impl) impl->play((side==encounter::Side::vehicle ? impl->driver : impl->troop).move);
}
void Feedback::attack(encounter::Side side)
{
    if (impl) impl->play((side==encounter::Side::vehicle ? impl->driver : impl->troop).attack);
}
} // namespace ra2::simulation::production
