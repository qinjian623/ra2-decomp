// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include "trial_campaign.h"
#include "input_events.h"
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "_map.h"
#include "_rect.h"
#include "_tactica.h"
#include "_rand.h"
#include "campaign.h"
#include "conquer.h"
#include "enviro.h"
#include "house.h"
#include "saveload.h"
#include "scenario.h"
#include "session.h"
#include "../map/tiles/tiles.h"
#include "../map/objects/scenery.h"
#include "tactical.h"
#include "unit.h"
#include "cell.h"

const char* Map_Select_Advance(ScenarioClass*, const char*);

namespace ra2::trial {
namespace {
std::string level(int chapter, bool custom)
{
    if (!custom) return "INTERCEPT.MAP";
    char name[20];
    std::snprintf(name,sizeof(name),"PART%02d.MAP",chapter);
    return name;
}
void select_art(unsigned chapter)
{
    tiles::FieldArt::select(chapter);
    objects::FieldScenery::select(chapter);
}

constexpr int limit = 30;

bool click(const Coord& point)
{
    Point2D p;
    return TacticalMap->Coord_To_Pixel(point,p) &&
           events::push_click(SDL_Point{p.X + TacticalRect.X, p.Y + TacticalRect.Y});
}
} // namespace

bool Campaign::attach(int count)
{
    if (count < 2 || count > 16) return false;
    chapters = count;
    custom = true;
    return load(nullptr, true);
}

bool Campaign::load(const char* save, bool already_loaded)
{
    const auto id = CampaignClass::From_Name("TestMission");
    if (id == CAMPAIGN_NONE) return false;
    // Read_Scenario and Load_Game both clear the world. Init_Campaigns
    // replaces the CampaignClass that owns the initial scenario name.
    const std::string first = Campaigns[id]->ScenarioName;
    if (Scen->IsInputLocked) Unlock_Scenario_Input();
    if (save) {
        if (!Load_Game(save) || Scen->Campaign != id) return false;
        chapter = Scen->Stage + 1;
        if (custom) select_art(chapter);
    } else {
        if (custom) select_art(chapter);
        const auto name = chapter == 1 ? first : level(chapter,custom);
        if (!already_loaded) {
            // ScenarioClass retains the previous names if a field is omitted.
            Scen->NextScenarioName[0] = Scen->AltNextScenarioName[0] = '\0';
            if (!Read_Scenario(name.c_str())) return false;
        }
        if (!PlayerPtr) return false;
        Scen->Campaign = id;
        if (chapter > 1) Environment.Restore();
    }
    if (!PlayerPtr || chapter < 1 || chapter > chapters || Scen->Stage != chapter-1 ||
        strcasecmp(Scen->ScenarioName,(chapter == 1 ? first : level(chapter,custom)).c_str())) return false;
    if (chapter < chapters && strcasecmp(Scen->NextScenarioName,level(chapter+1,custom).c_str())) return false;
    std::printf("ra2: campaign %d %s, frame %d, relay %d, credits %d\n", chapter,
                Scen->ScenarioName,Frame,int(Scen->GlobalFlags[12].Value),int(PlayerPtr->Available_Money()));
    return true;
}

bool Campaign::next() const
{
    return chapter < chapters && PlayerWins && !PlayerLoses && Scen->IsNoMapSel && !Scen->IsEndOfGame;
}

bool Campaign::advance()
{
    if (!next()) return false;
    const bool alternate = custom && Scen->GlobalFlags[1].Value && Scen->AltNextScenarioName[0];
    const char* target = alternate ? Scen->AltNextScenarioName : Scen->NextScenarioName;
    int selected = chapter + 1;
    if (alternate) {
        // The campaign list permits only forward branches that skip a map.
        ++selected;
        while (selected <= chapters && strcasecmp(target,level(selected,true).c_str())) ++selected;
        if (selected > chapters) return false;
    }
    if (strcasecmp(target,level(selected,custom).c_str()) ||
        !Map_Select_Advance(Scen,target) || Scen->Stage != selected - 1 ||
        strcasecmp(Scen->ScenarioName,target)) return false;
    Environment.Store();
    chapter = Scen->Stage + 1;
    return true;
}

void Campaign::draw(pixels::Canvas c, bool ready, bool paused, const char* result, const char* note) const
{
    using namespace pixels;
    c.box(0,0,c.width,c.height,dark);
    c.box(0,0,1,c.height,border);
    c.box(16,22,34,3,cyan);
    c.label(16,40,"CAMPAIGN",paper);
    c.label(16,72,chapter == 1 ? "1 / 2   RELAY" : "2 / 2   INTERCEPT",cyan,1);
    c.label(16,119,"OBJECTIVE",muted,1);
    c.label(16,145,chapter == 1 ? "REACH THE GOLD ZONE" : "DESTROY THE BLUE SCOUT",paper,1);
    char numbers[24];
    if (chapter == 1) {
        c.label(16,180,"TIME LEFT",muted,1);
        const int left = std::max(0,limit - Frame/TICKS_PER_SECOND);
        std::snprintf(numbers,sizeof(numbers),"%02d",left);
        c.label(16,201,numbers,amber,3);
        c.box(16,237,136,5,border);
        c.box(16,237,136*left/limit,5,amber);
    } else {
        for (int i = 0; i < Units.Count(); ++i) {
            const auto* unit = Units[i];
            const bool enemy = unit->House != PlayerPtr;
            int y = enemy ? 230 : 182;
            const Color color = enemy ? rgb(0x77b5fa) : rgb(0xf88879);
            c.label(16,y,enemy ? "BLUE SCOUT" : "YOUR SCOUT",color,1);
            c.box(16,y+19,136,6,border);
            c.box(16,y+19,136*std::clamp(unit->Strength,0,120)/120,6,color);
        }
    }
    c.box(1,281,c.width-1,52,rgb(0x152d35));
    c.label(16,292,result ? result : ready ? "READY TO START" : paused ? "PAUSED" : "BATTLE ACTIVE",cyan,1);
    c.label(16,314,Scen->GlobalFlags[12].Value ? "RELAY ONLINE" : "RELAY OFFLINE",muted,1);
    if (result) {
        c.label(16,364,next() ? "ENTER NEXT MISSION" :
            PlayerWins ? "CAMPAIGN COMPLETE" : Session.Record ? "MISSION FAILED" : "PRESS R TO START AGAIN",amber,1);
        c.label(16,395,"F12 OR ESC TO LEAVE",paper,1);
    } else {
        c.label(16,364,"SELECT RED SCOUT",paper,1);
        c.label(16,387,chapter == 1 ? "CLICK THE GOLD ZONE" : "CLICK BLUE TO ATTACK",paper,1);
        c.label(16,420,"SPACE PAUSE / PLAY",paper,1);
        if (Session.Record) {
            c.label(16,443,"F6 DISK SAVE",paper,1);
            c.label(16,466,"F7 NAMED SAVE",paper,1);
        } else {
            c.label(16,443,"ESC  GAME OPTIONS",paper,1);
            c.label(16,466,"R RESTART  F12 EXIT",paper,1);
            c.label(16,489,"F7 SAVE   F8 LOAD",paper,1);
        }
        c.label(16,512,"F1 BRIEFING",paper,1);
    }
    c.box(16,532,136,1,border);
    c.label(16,550,"F5/F9 QUICK SAVE/LOAD",amber,1);
    c.label(16,574,note ? note : "F6/F10 DISK SAVE/LOAD",muted,1);
}

// Exercise the same messages as interactive play. The engine decides the
// outcome from the map's triggers, including the timeout in the first map.
bool CampaignExercise::input(const Campaign& campaign, bool paused, bool ended)
{
    using events::push_key;
    const bool named = std::getenv("RA2_TEST_SLOT") != nullptr;
    const auto relay = [] { return Scen->GlobalFlags[12].Value && PlayerPtr->Available_Money() == 17000; };
    if (Frame > 600) return false;
    switch (stage) {
    case 0: if (Frame == 4) {
        ++stage;
        return campaign.number() == 1 && Units.Count() == 1 && push_key(SDL_SCANCODE_SPACE);
    } break;
    case 1: if (ended) {
        ++stage;
        return PlayerLoses && Frame >= limit*TICKS_PER_SECOND && push_key(SDL_SCANCODE_R);
    } break;
    case 2: if (Frame == 4) {
        ++stage;
        return !PlayerLoses && !Scen->GlobalFlags[12].Value && click(Units[0]->PositionCoord);
    } break;
    case 3: if (Frame == 10) {
        ++stage;
        return Units[0]->IsSelected && click(Map[Cell(21,17)].Center_Coord());
    } break;
    case 4: if (ended) {
        ++stage;
        return campaign.next() && Scen->GlobalFlags[12].Value && push_key(SDL_SCANCODE_RETURN);
    } break;
    case 5: if (Frame == 4) {
        ++stage;
        return campaign.number() == 2 && Units.Count() == 2 && relay() && push_key(named ? SDL_SCANCODE_F7 : SDL_SCANCODE_F5);
    } break;
    case 6: if (Frame == 4 || Frame == 5) { ++stage; return push_key(SDL_SCANCODE_R); } break;
    case 7: if (Frame == 4) {
        ++stage;
        return campaign.number() == 2 && relay() && push_key(named ? SDL_SCANCODE_F8 : SDL_SCANCODE_F9);
    } break;
    case 8: ++stage; return paused && Frame == 4 && relay() && push_key(SDL_SCANCODE_SPACE);
    case 9: if (Frame == 8) { ++stage; return click(Units[0]->PositionCoord); } break;
    case 10: if (Frame == 13) {
        ++stage;
        return Units[0]->IsSelected && click(Units[1]->PositionCoord);
    } break;
    case 11: if (ended) {
        ++stage;
        return PlayerWins && !campaign.next() && Units.Count() == 1 && push_key(SDL_SCANCODE_R);
    } break;
    case 12: if (Frame == 4) {
        ++stage;
        return campaign.number() == 2 && relay() && Units.Count() == 2;
    } break;
    case 13: ++stage; return push_key(SDL_SCANCODE_F12);
    }
    return true;
}
} // namespace ra2::trial
