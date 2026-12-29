# SPDX-License-Identifier: GPL-3.0-or-later
"""Maneuvers relative to public starts and current player observations."""
from math import hypot

from .tactics import distance

SKIRMISHERS = {"HTNK", "MTNK", "LTNK", "TNKD", "TTNK", "SNIPE", "VIRUS", "FV", "HTK"}
CLOSE_RANGE = {"DRON", "BRUTE", "E2", "DOG", "ADOG"}


class Maneuvers:
    def __init__(self, home, destination, flank):
        self.home = home
        self.goal = destination
        self.flank = flank
        self.retreating = {}
        self.legs = {}
        self.complete = set()
        self.slot = {"infantry": 0, "vehicle": 0}

    def flank_order(self, frame, unit):
        uid, kind = unit["id"], unit["kind"]
        if uid in self.complete:
            return None
        if uid not in self.legs:
            self.slot[kind] += 1
            if self.slot[kind] % 3 != 2:
                self.complete.add(uid)
                return None
            # Send one of every three tanks and infantry around a flank.
            # The public start positions alone define the first waypoint.
            hx, hy = self.home["x"], self.home["y"]
            dx, dy = self.goal[0] - hx, self.goal[1] - hy
            scale = min(0.18, 10 / max(1, hypot(dx, dy))) * (1 if dx > 0 else -1)
            point = dict(x=round(hx + dx*.64 - dy*scale), y=round(hy + dy*.64 + dx*scale))
            self.legs[uid] = frame + 1600, point
        end, point = self.legs[uid]
        if frame >= end or distance(unit, point) <= 4**2:
            self.complete.add(uid)
            return None
        return ("move", uid, point["x"], point["y"])

    def adjust(self, frame, unit, action, contacts, squad, stats):
        if not action:
            return None
        uid = unit["id"]
        if (self.flank and action[0] == "move" and action[2:] == self.goal and frame < 6500
                and not any(e["kind"] == "building" for e in contacts.values())):
            return self.flank_order(frame, unit) or action
        if unit["name"] not in SKIRMISHERS or distance(unit, self.home) <= 11**2:
            return action
        if self.retreating.get(uid, 0) > frame:
            return None
        # Use the actual bullet timestamp. An accepted attack order does not
        # mean a shell has left the barrel. Avoid retreating without cover.
        shot = unit.get("last_shot", -1)
        if (action[0] != "attack" or shot < 0 or frame - shot > 12 or unit.get("burst_index", 0)
                or unit.get("reload", 48) <= 12):
            return action
        target = contacts[action[2]]
        if target["kind"] == "building":
            return action
        wounded = unit["hp"] < stats[unit["name"]]["hp"] * .45
        danger = target["name"] in CLOSE_RANGE and distance(unit, target) < 5**2
        if (wounded or danger) and any(v["id"] != uid and distance(unit, v) < 6**2 for v in squad):
            # Start turning back toward the fight before the next round is ready.
            self.retreating[uid] = frame + min(36, unit.get("reload", 48) - 12)
            return ("move", uid, self.home["x"], self.home["y"])
        return action
