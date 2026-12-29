# SPDX-License-Identifier: GPL-3.0-or-later
"""Example Soviet player. Inputs come from the human seat and public map starts."""
from collections import Counter

GUARD = 5
HEALTH = {"red": 0, "yellow": 1, "green": 2}
SIEGE_PRIORITY = {"GACNST": 0, "GAPILE": 1, "GAWEAP": 2, "GAPOWR": 3, "GAPILL": 4}


def distance(a, b):
    return (a["x"] - b["x"])**2 + (a["y"] - b["y"])**2


class Commander:
    def __init__(self, match, *, tank_delay=780):
        self.destination = tuple(match["other_spawn"])
        self.home = dict(zip(("x", "y"), match["spawn"]))
        self.tank_delay = tank_delay
        self.last = {}
        self.release_until = 0

    @staticmethod
    def build(obs, production, siege):
        counts = Counter(obj["name"] for obj in obs["own"])
        available, busy = production["available"], production["busy"]
        if not counts["NACNST"]:
            truck = next((o for o in obs["own"] if o["kind"] == "mcv"), None)
            if truck and truck["mission"] == GUARD and truck["controllable"]:
                yield ("deploy", truck["id"])
        if production["ready"]:
            yield ("place",)
        elif not busy["building"]:
            plan = ["NAPOWR", "NAHAND", "NAREFN", "NAWEAP", "NAREFN", "NAPOWR", "NAWEAP"]
            if siege and not counts["NARADR"] and "NARADR" in available:
                plan.insert(0, "NARADR")
            for name in plan:
                if counts[name]:
                    counts[name] -= 1
                else:
                    if name in available:
                        yield ("produce", name)
                    break
        if not busy["unit"] and "HTNK" in available:
            miners = sum(o["kind"] == "harvester" for o in obs["own"])
            if not miners and "HARV" in available:
                yield ("produce", "HARV")
            elif siege and counts["V3"] < 4 and "V3" in available:
                yield ("produce", "V3")
            else:
                yield ("produce", "HTNK")
        if not busy["infantry"] and "E2" in available and obs["money"] > 1800 and counts["E2"] < 20:
            yield ("produce", "E2")

    def combat(self, frame, unit, enemies, rally):
        tank = unit["kind"] == "vehicle"
        if tank and frame < self.tank_delay:
            return None
        uid = unit["id"]
        if unit["name"] == "V3":
            # Let the engine stop at missile range instead of driving into defenses.
            goals = [e for e in enemies if e["kind"] == "building"]
            if goals:
                target = min(goals, key=lambda e: (SIEGE_PRIORITY.get(e["name"], 5), distance(unit, e)))
                return ("attack", uid, target["id"])
        # Engage nearby armor with tanks, use conscripts against infantry.
        near = [e for e in enemies if distance(unit, e) <= 11**2 and not e["airborne"]
                and e["kind"] != "aircraft"]
        if near:
            def priority(e):
                if e["kind"] == ("vehicle" if tank else "infantry"):
                    group = 0
                elif e["kind"] in ("vehicle", "infantry"):
                    group = 1
                elif e["name"] in ("GACNST", "GAPILL", "GAPRIS"):
                    group = 2
                elif e["kind"] == "building":
                    group = 3
                else:
                    group = 4
                return group, 36 * HEALTH[e["health"]] + distance(unit, e), e["id"]
            return ("attack", uid, min(near, key=priority)["id"])
        if rally and distance(unit, self.home) < 14**2 and uid not in self.last:
            return None
        structures = [e for e in enemies if e["kind"] == "building"]
        if structures:
            goal = min(structures, key=lambda e: distance(unit, e))
            return ("move", uid, goal["x"], goal["y"])
        return ("move", uid, *self.destination)

    def decide(self, state):
        obs, frame = state["obs"], state["frame"]
        if obs["input_locked"]:
            return []
        siege = frame >= 10800 and any(e["kind"] == "building" for e in obs["contacts"])
        actions = list(self.build(obs, state["production"], siege))
        force = [u for u in obs["own"] if u["controllable"] and u["armed"] and "ENGINEER" not in u["name"]
                 and u["kind"] in ("infantry", "vehicle")]
        # A failed opening leaves the factory exposed. Keep new arrivals near
        # the yard until there are enough tanks to go out together.
        away = [u for u in force if distance(u, self.home) >= 14**2]
        tanks = sum(u["name"] == "HTNK" for u in force)
        if tanks >= 5 or len(away) >= 6:
            self.release_until = frame + 360
        rally = (frame > 2300 and frame > self.release_until and
                 any(o["name"] == "NAWEAP" for o in obs["own"]))
        for unit in force:
            action = self.combat(frame, unit, obs["contacts"], rally)
            if action is None:
                continue
            uid = unit["id"]
            old, sent = self.last.get(uid, (None, -1000))
            if old == action and frame - sent < (36 if unit["mission"] == GUARD else 180):
                continue
            self.last[uid] = action, frame
            actions.append(action)
            if len(actions) == 64:
                break
        return actions
