// SPDX-License-Identifier: GPL-3.0-or-later
#include "arsenal.h"
#include <iomanip>
#include <ostream>
#include <string_view>
#include <unordered_set>
#include "always.h"
#include "globals.h"
#include "geometry.h"
#include "unittype.h"
#include "builtype.h"
#include "weapon.h"
#include "bullettype.h"
#include "warhead.h"

namespace ra2::bot {
namespace {
const char* kind(const TechnoTypeClass& type)
{
    switch (type.Fetch_RTTI()) {
    case RTTI_BUILDINGTYPE: return "building";
    case RTTI_INFANTRYTYPE: return "infantry";
    case RTTI_AIRCRAFTTYPE: return "aircraft";
    case RTTI_UNITTYPE:
        if (type.DeploysInto && type.DeploysInto->IsConstructionYard) return "mcv";
        return static_cast<const UnitTypeClass&>(type).Harvester ? "harvester" : "vehicle";
    default: return nullptr;
    }
}

void weapons(std::ostream& out, const TechnoTypeClass& type, bool elite)
{
    out << '[';
    bool comma = false;
    // Ordinary units use slots 0 and 1. IFVs and staged weapons can use more.
    // Empty slots must not change subsequent slot numbers.
    for (int slot = 0; slot < TechnoTypeClass::MAX_WEAPONS; ++slot) {
        const auto* normal = type.Weapons[slot].Weapon;
        const auto* w = elite ? type.EliteWeapons[slot].Weapon : normal;
        if (!w || (elite && w == normal) || !w->Bullet || !w->WarheadPtr) continue;
        const auto& wh = *w->WarheadPtr;
        if (comma) out << ',';
        comma = true;
        out << "{\"slot\":" << slot << ",\"name\":" << std::quoted(w->Name())
            << ",\"damage\":" << w->Attack << ",\"range\":" << double(w->Range) / CELL_LEPTON_W
            << ",\"min_range\":" << double(w->MinimumRange) / CELL_LEPTON_W
            << ",\"rof\":" << w->ROF << ",\"burst\":" << w->Burst
            << ",\"aa\":" << w->Bullet->IsAntiAircraft << ",\"ag\":" << w->Bullet->IsAntiGround
            << ",\"warhead\":" << std::quoted(wh.Name()) << ",\"verses\":[";
        // Already parsed by the engine. A 100% armor modifier is 1.0 here.
        for (int i = 0; i < ARMOR_COUNT; ++i) out << (i ? "," : "") << wh.Modifier[i];
        out << "],\"spread\":" << wh.SpreadFactor << ",\"percent_at_max\":" << wh.PercentAtMax
            << ",\"affects_allies\":" << wh.AffectsAllies << ",\"mind_control\":" << wh.MindControl
            << ",\"psychic_damage\":" << wh.PsychicDamage << ",\"temporal\":" << wh.Temporal
            << ",\"parasite\":" << wh.Parasite << ",\"spawner\":" << w->Spawner
            << ",\"suicide\":" << w->Suicide << ",\"never_use\":" << w->NeverUse
            << ",\"fire_while_moving\":" << w->FireWhileMoving << '}';
    }
    out << ']';
}
} // namespace

void write_arsenal(std::ostream& out)
{
    const auto flags = out.flags();
    const auto precision = out.precision();
    out << std::boolalpha << std::setprecision(12) << '{';
    std::unordered_set<std::string_view> names;
    // TechnoTypes holds the rules catalog, independent of what either side owns.
    for (int i = 0; i < TechnoTypes.Count(); ++i) {
        const auto* t = TechnoTypes[i];
        if (!t || t->MaxStrength <= 0 || !*t->Name()) continue;
        const auto* category = kind(*t);
        if (!category || !names.emplace(t->Name()).second) continue;
        if (names.size() > 1) out << ',';
        // Invert TechnoTypeClass::Read_INI's floor(Speed * 256 / 100).
        const int speed = (int(t->MaxSpeed) * 100 + MPH_LIGHT_SPEED) / (MPH_LIGHT_SPEED + 1);
        out << std::quoted(t->Name()) << ":{\"kind\":\"" << category << "\",\"armor\":" << int(t->Armor)
            << ",\"hp\":" << t->MaxStrength << ",\"cost\":" << t->Cost << ",\"speed\":" << speed
            << ",\"sight\":" << t->SightRange << ",\"naval\":" << t->Naval
            << ",\"underwater\":" << t->Underwater << ",\"jumpjet\":" << t->JumpJet
            << ",\"immune_psionics\":" << t->ImmuneToPsionics
            << ",\"immune_psionic_weapons\":" << t->ImmuneToPsionicWeapons
            << ",\"air_range_bonus\":" << double(t->AirRangeBonus) / CELL_LEPTON_W
            << ",\"land_targeting\":" << t->LandTargeting << ",\"naval_targeting\":" << t->NavalTargeting
            << ",\"mobile_fire\":" << t->MobileFire << ",\"gunner\":" << t->Gunner
            << ",\"passenger_limit\":" << t->MaxPassengers
            << ",\"detect_disguise\":" << t->DetectDisguise
            << ",\"detect_range\":" << t->DetectDisguiseRange
            << ",\"gattling\":" << t->IsGattling << ",\"weapons\":";
        weapons(out, *t, false);
        out << ",\"elite_weapons\":";
        weapons(out, *t, true);
        out << '}';
    }
    out << '}';
    out.flags(flags);
    out.precision(precision);
}
} // namespace ra2::bot
