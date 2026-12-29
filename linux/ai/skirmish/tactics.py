# SPDX-License-Identifier: GPL-3.0-or-later
"""Rank legal attack cursors using the installed game's weapons and armor."""
from math import sqrt

YARDS = {"GACNST", "NACNST", "YACNST"}
FACTORIES = {"GAWEAP", "NAWEAP", "YAWEAP"}
BARRACKS = {"GAPILE", "NAHAND", "YABRCK"}
DEFENSE = {"GAPILL", "GAGUN", "ATESLA", "NALASR", "TESLA", "YAGGUN", "YAPSYT", "GTGCAN"}
ARTILLERY = {"V3", "TELE", "SREF"}
RAIDERS = {"GHOST", "TANY", "BORIS", "IVAN"}
PSYCHICS = {"YURI", "YURIPR", "MIND"}
HEALTH = {"red": 1.7, "yellow": 1.3, "green": 1.0}


def distance(a, b):
    return (a["x"] - b["x"])**2 + (a["y"] - b["y"])**2


def siege_priority(enemy):
    name = enemy["name"]
    if name in YARDS:
        return 0
    if name in BARRACKS:
        return 1
    if name in FACTORIES:
        return 2
    if name in DEFENSE:
        return 3
    return 4


class Tactics:
    def __init__(self, rules):
        self.rules = rules
        self.weapons = {}
        for name, data in rules.items():
            slots = {w["slot"]: w for w in data["weapons"]}
            self.weapons[name, False] = slots
            self.weapons[name, True] = slots | {w["slot"]: w for w in data["elite_weapons"]}

    def danger(self, unit, enemy, d=None):
        """Upper bound from ordinary public weapon types, not an enemy's current orders."""
        u = self.rules[unit["name"]]
        other = self.rules.get(enemy["name"], {})
        armor = u["armor"]
        damage = 0.0
        # We do not know the opponent's reload timer, upgrades or weapon selection.
        for w in other.get("weapons", ())[:2]:
            if not w["ag"] or w["never_use"]:
                continue
            if d is not None and not w["min_range"] <= d <= w["range"] + 2:
                continue
            if w["mind_control"] and not u.get("immune_psionics"):
                return 1.0
            if w["psychic_damage"] and u.get("immune_psionic_weapons"):
                continue
            if 0 <= armor < len(w["verses"]):
                hit = w["damage"] * w["verses"][armor] * max(1, w["burst"])
                damage = max(damage, hit * (1 + 60 / max(1, w["rof"])))
        return min(1.0, damage / max(1, unit.get("hp", u.get("hp", 100))))

    def score(self, unit, enemy, w, d):
        victim = self.rules.get(enemy["name"], {})
        if not w:
            return 0
        if enemy["airborne"] and not w["aa"]:
            return 0
        if not enemy["airborne"] and not w["ag"]:
            return 0
        if w["mind_control"]:
            if victim.get("immune_psionics") or enemy["kind"] == "building" and unit["name"] != "YURIPR":
                return 0
            return (1 + victim.get("cost", 0) / 200) / (1 + max(0, d - w["range"]))
        if w["psychic_damage"] and victim.get("immune_psionic_weapons"):
            return 0
        armor = victim.get("armor", 0)
        modifier = w["verses"][armor] if 0 <= armor < len(w["verses"]) else 1
        if modifier <= 0 or w["damage"] <= 0 or w["never_use"]:
            return 0
        # Estimate sustained fire. A red bar can be finished quickly, but
        # pursuing it far past a nearer firing line wastes several volleys.
        damage = w["damage"] * modifier * max(1, w["burst"]) / max(1, w["rof"])
        reach = w["range"] + (self.rules[unit["name"]]["air_range_bonus"] if enemy["airborne"] else 0)
        gap = max(0, d - reach - 0.5, w["min_range"] - d)
        value = 1
        if enemy["name"] in PSYCHICS or enemy["name"] in {"DRON", "GGI", "SREF", "DESO"}:
            value = 2.0
        elif enemy["airborne"]:
            value = 2.5
        elif enemy["kind"] == "building":
            value = 1.35 if enemy["name"] in DEFENSE else 0.35 if enemy["name"] in YARDS else 0.1
        elif enemy["kind"] == "harvester":
            value = 0.35
        value *= 1 + self.danger(unit, enemy, d)
        return damage * value * HEALTH[enemy["health"]] / (1 + 0.48 * gap + 0.05 * d)

    def close_cover(self, unit, contacts):
        """Commandos can be killed by a dog while running to a building."""
        weapons = self.weapons.get((unit["name"], unit["elite"]), {})
        threats = []
        for uid, slot in unit["targets"]:
            e = contacts[uid]
            if e["kind"] != "infantry" or e["airborne"]:
                continue
            gun = weapons.get(slot)
            if not gun:
                continue
            d = sqrt(distance(unit, e))
            if gun["min_range"] <= d <= gun["range"] and self.score(unit, e, gun, d) > 0:
                threats.append((e["name"] not in ("ADOG", "DOG"), d, uid))
        if threats:
            return min(threats)[-1]

    def target(self, unit, contacts):
        """Choose among contacts the human player could currently click."""
        weapons = self.weapons.get((unit["name"], unit["elite"]), {})
        choices = []
        for uid, slot in unit["targets"]:
            e = contacts[uid]
            d = sqrt(distance(unit, e))
            w = weapons.get(slot)
            if unit["name"] in RAIDERS and e["kind"] == "building":
                # The demolitions and airstrike cursors use a different
                # payload from the infantryman's rifle.
                score = 18 - 3 * siege_priority(e) - d * 0.2
            elif unit["name"] in ARTILLERY and e["kind"] == "building":
                if not w or d < w["min_range"]:
                    continue
                score = 1000 - 30 * siege_priority(e) - d
            else:
                if not w or d > max(10, w["range"] + 4):
                    continue
                score = self.score(unit, e, w, d)
            if score > 0:
                choices.append((score, -uid, e))
        return max(choices)[2] if choices else None

    def too_close(self, unit, contacts):
        if unit["name"] not in ARTILLERY:
            return False
        weapons = self.weapons.get((unit["name"], unit["elite"]), {})
        for uid, slot in unit["targets"]:
            e = contacts[uid]
            w = weapons.get(slot)
            if w and e["kind"] == "building" and distance(unit, e) < w["min_range"]**2:
                return True
        return False

    def deploy(self, unit, enemies):
        if unit["name"] not in ("E1", "GGI") or not unit["can_deploy"] or unit["deployed"]:
            return False
        secondary = self.weapons.get((unit["name"], unit["elite"]), {}).get(1)
        if not secondary:
            return False
        for e in enemies:
            if not secondary["aa" if e["airborne"] else "ag"]:
                continue
            if unit["name"] == "GGI" and e["kind"] == "infantry" and not e["airborne"]:
                continue
            if secondary["min_range"]**2 <= distance(unit, e) <= secondary["range"]**2:
                return True
        return False
