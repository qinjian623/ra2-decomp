# SPDX-License-Identifier: GPL-3.0-or-later
"""Direct the player's strike aircraft and warships from visible contacts."""
from itertools import product
from math import sqrt

from .tactics import ARTILLERY, DEFENSE, FACTORIES, HEALTH, YARDS, distance

JETS = {"ORCA", "BEAG"}
AIR = JETS | {"JUMPJET", "ZEP", "DISK"}
SHIPS = {"DEST", "HYD", "AEGIS", "SUB", "CARRIER", "DRED", "BSUB"}
TANKS = ARTILLERY | {"HTNK", "MTNK", "LTNK", "TTNK", "TNKD", "APOC"}
ATTACK = 1


def effect(gun, armor):
    """Check damage compatibility, not the outcome of a future hit."""
    if gun.get("never_use"):
        return 0
    # A launcher designates a target. Its own Damage is not the payload.
    if gun.get("spawner"):
        return 1
    if gun["damage"] <= 0:
        return 0
    verses = gun["verses"]
    return verses[armor] if 0 <= armor < len(verses) else 1


def exposure(unit, goal, reach, defenses):
    """Visible AA circles crossed before reaching firing distance."""
    x, y = unit["x"], unit["y"]
    dx, dy = goal["x"] - x, goal["y"] - y
    length2 = max(1, dx * dx + dy * dy)
    end = max(0, 1 - max(0, reach - 1) / sqrt(length2))
    for e, low, radius in defenses:
        ex, ey = e["x"] - x, e["y"] - y
        if low and max(ex**2 + ey**2, (ex - end*dx)**2 + (ey - end*dy)**2) < low**2:
            continue
        t = min(end, max(0, (dx * ex + dy * ey) / length2))
        if (ex - t * dx)**2 + (ey - t * dy)**2 <= radius**2:
            yield e["id"]


class Support:
    def __init__(self, arsenal, home, destination, *, combined=False):
        self.rules = arsenal
        self.home = home
        self.goal = dict(zip(("x", "y"), destination))
        self.last = {}
        self.threats = set()
        self.combined = combined
        self.strikes = set()
        self.survey = None
        self.water = None
        self.basins = {}
        self.blocked = set()
        self.station = {}

    def feedback(self, previous, results):
        """A scouted water tile beside a bridge may still reject a move."""
        for order, reason in zip(previous, results):
            if reason not in ("cannot_move", "out_of_bounds") or order[0] != "move":
                continue
            if self.last.get(order[1], (None,))[0] != order:
                continue
            cell = tuple(order[2:])
            if self.water and cell in self.water:
                self.blocked.add(cell)
                self.basins.clear()

    def handles(self, unit):
        # Airfield jets only. Carrier aircraft, missiles and transports follow
        # their own engine missions or the transport controller.
        name = unit["name"]
        return name in AIR or (name in SHIPS and self.rules.get(name, {}).get("naval", False))

    def shots(self, unit, contacts):
        rules = self.rules.get(unit["name"], {})
        guns = {w["slot"]: w for w in rules.get("weapons", ())}
        if unit.get("elite"):
            guns.update((w["slot"], w) for w in rules.get("elite_weapons", ()))
        for uid, slot in unit["targets"]:
            enemy = contacts.get(uid)
            gun = guns.get(slot)
            if not gun or not enemy or not gun["aa" if enemy["airborne"] else "ag"]:
                continue
            victim = self.rules.get(enemy["name"], {})
            if unit["name"] in ("SUB", "BSUB") and not gun.get("spawner") and not victim.get("naval"):
                continue
            factor = effect(gun, victim.get("armor", -1))
            if factor <= 0:
                continue
            reach = gun["range"] + (rules.get("air_range_bonus", 0) if enemy["airborne"] else 0)
            d = sqrt(distance(unit, enemy))
            value = 5 if enemy["name"] in YARDS else 3 if enemy["name"] in FACTORIES | DEFENSE else 1
            if enemy["airborne"] or victim.get("naval"):
                value = 4
            score = value * factor * HEALTH[enemy["health"]] / (1 + d / 20)
            yield score, uid, d, gun["min_range"], reach

    def defenses(self, contacts, armor):
        for enemy in contacts.values():
            rules = self.rules.get(enemy["name"], {})
            # Other IFV payloads and elite upgrades are not known to the player.
            slots = 1 if rules.get("gunner") else 2
            for w in rules.get("weapons", ()):
                if w["slot"] < slots and w["aa"] and effect(w, armor) > 0:
                    yield enemy, w["min_range"], w["range"] + rules.get("air_range_bonus", 0)

    def suppress(self, unit, contacts):
        """Cover a current air operation, without sending tanks across the map."""
        if not (self.threats or self.strikes) or unit["name"] not in TANKS or not unit["controllable"]:
            return None
        choices = []
        for score, uid, d, low, high in self.shots(unit, contacts):
            if contacts[uid]["airborne"] or d < low:
                continue
            if uid in self.threats and d <= high + 2:
                choices.append((2, score, uid))
            elif uid in self.strikes and d <= high and contacts[uid]["kind"] != "infantry":
                choices.append((1, score, uid))
        return max(choices)[2] if choices else None

    def air_order(self, unit, contacts, group):
        uid = unit["id"]
        jet = unit["name"] in JETS
        armor = self.rules.get(unit["name"], {}).get("armor", -1)
        defenses = list(self.defenses(contacts, armor))
        choices = []
        for score, target, d, low, high in self.shots(unit, contacts):
            if d < low:
                continue
            e = contacts[target]
            crossed = set(exposure(unit, e, high, defenses))
            self.threats.update(crossed)
            if crossed:
                # Do not cross overlapping batteries. A group can concentrate
                # on one exposed battery, or finish it when already damaged.
                if crossed != {target} or (group < 2 and d > high and e["health"] != "red"):
                    continue
                score *= 0.6
            choices.append((score * (1.5 if target in self.strikes else 1), target))
        if jet and unit["mission"] == ATTACK:
            return None  # Do not interrupt an attack run before weapon release.
        if choices:
            return ("attack", uid, max(choices)[1])
        if jet:
            return None
        blocked = set(exposure(unit, self.goal, 0, defenses))
        self.threats.update(blocked)
        goal = self.home if blocked else self.goal
        if distance(unit, goal) > 3**2:
            return ("move", uid, goal["x"], goal["y"])

    def basin(self, start):
        if self.water is None:
            self.water = {(x, y) for y, left, right, kind in self.survey["runs"]
                          if kind == "water" for x in range(left, right + 1)}
        if start not in self.water:
            return (), None
        if start not in self.basins:
            seen = {start}
            todo = [start]
            while todo:
                x, y = todo.pop()
                for p in ((x-1, y), (x+1, y), (x, y-1), (x, y+1)):
                    if p in self.water and p not in seen:
                        seen.add(p)
                        todo.append(p)
            def cost(p):
                x, y = p
                adjacent = ((x-1, y), (x+1, y), (x, y-1), (x, y+1))
                sides = sum(t in seen and t not in self.blocked for t in adjacent)
                d = (x - self.goal["x"])**2 + (y - self.goal["y"])**2
                return sqrt(d) + (2 if sides < 3 else 0), d, p

            frontier = min(seen - self.blocked, key=cost, default=None)
            self.basins.update(dict.fromkeys(seen, (seen, frontier)))
        return self.basins[start]

    def ship_order(self, unit, contacts, frame):
        uid = unit["id"]
        shots = sorted(self.shots(unit, contacts), reverse=True)
        in_range = [(self.combined and target in self.threats, target in self.strikes, score, target)
                    for score, target, d, low, high in shots if low <= d <= high]
        if in_range:
            return ("attack", uid, max(in_range)[-1])
        old, sent = self.last.get(uid, (None, -1000))
        if not self.survey or (old and old[0] == "move" and frame - sent < 90):
            return None
        start = unit["x"], unit["y"]
        water, frontier = self.basin(start)
        if not water:
            return None
        # Approach a shore target from a known firing position. When there
        # is none, scout the connected water nearest the public second start.
        for _, target, _, low, high in shots:
            x, y = contacts[target]["x"], contacts[target]["y"]
            r = int(high)
            # Search just the weapon's reach instead of the whole ocean per contact.
            cells = product(range(x-r, x+r+1), range(y-r, y+r+1))
            positions = (p for p in cells if p in water and p not in self.blocked
                         and low**2 <= (p[0]-x)**2 + (p[1]-y)**2 <= high**2)
            goal = min(positions, default=None, key=lambda p: ((p[0]-start[0])**2 + (p[1]-start[1])**2, p))
            if goal:
                break
        else:
            goal = frontier
            # A coastal waypoint can be adjusted by the game. An escort
            # reaching the same stretch of coast repeatedly should hold it.
            if self.combined and unit["name"] in ("DEST", "HYD") and goal:
                move = ("move", uid, *goal)
                near = (start[0] - goal[0])**2 + (start[1] - goal[1])**2 <= 2**2
                if not near or old != move:
                    self.station.pop(uid, None)
                elif goal != start:
                    point, since, retries = self.station.get(uid, (goal, frame, 0))
                    if point != goal:
                        since, retries = frame, 0
                    if retries >= 3 and frame - since >= 540:
                        return None
                    self.station[uid] = goal, since, retries + 1
        if goal and goal != start:
            return ("move", uid, *goal)

    def orders(self, state, survey):
        obs, frame = state["obs"], state["frame"]
        self.threats.clear()
        self.strikes.clear()
        if obs["input_locked"]:
            return []
        contacts = {e["id"]: e for e in obs["contacts"]}
        force = [u for u in obs["own"] if u["controllable"] and u["armed"] and self.handles(u)
                 and (u["name"] not in JETS or u["ammo"] > 0)]
        group = sum(u["name"] in AIR for u in force)
        if survey is not None and survey is not self.survey:
            self.survey = survey
            self.water = None
            self.basins.clear()
        actions = []
        # Aircraft identify blocked approaches first. Ships then cover them
        # from the water, and nearby ground guns can join the same attack.
        if self.combined:
            force.sort(key=lambda u: u["name"] not in AIR)
        for unit in force:
            if unit["name"] in AIR:
                order = self.air_order(unit, contacts, group)
            else:
                order = self.ship_order(unit, contacts, frame)
            if self.combined:
                target = order[2] if order and order[0] == "attack" else (
                    unit.get("target") if unit["mission"] == ATTACK else None)
                if target in contacts:
                    self.strikes.add(target)
            if not order:
                continue
            old, sent = self.last.get(unit["id"], (None, -1000))
            if old == order and (frame - sent < 90 or order[0] == "attack" and unit["mission"] == ATTACK):
                continue
            self.last[unit["id"]] = order, frame
            actions.append(order)
            if len(actions) == 64:
                break
        return actions
