# SPDX-License-Identifier: GPL-3.0-or-later
"""Use engineers, their transports and disguised spies through ordinary clicks."""
from math import cos, hypot, sin, tau

from .tactics import BARRACKS, FACTORIES, distance, siege_priority

POWER = {"GAPOWR", "NAPOWR", "YAPOWR", "NANRCT"}
REFINERIES = {"GAREFN", "NAREFN", "YAREFN"}
LABS = {"GATECH": "allied", "NATECH": "soviet", "YATECH": "yuri"}
POWERED = {"ATESLA", "TESLA", "GTGCAN", "YAPSYT", "YAGGUN", "NASAM", "NAFLAK"}


def intercepts(start, end, guard, radius):
    """Is a known detector on the way from the spy to this building?"""
    dx, dy = end["x"] - start["x"], end["y"] - start["y"]
    gx, gy = guard["x"] - start["x"], guard["y"] - start["y"]
    t = max(0, min(1, (gx*dx + gy*dy) / max(1, dx*dx + dy*dy)))
    return hypot(gx - t*dx, gy - t*dy) <= radius


class Operations:
    def __init__(self, rules, home, destination, transport=False):
        self.rules = rules
        self.home = home
        self.destination = destination
        self.transport = transport
        self.passenger = self.car = None
        self.loaded = False
        self.last = {}
        self.raided = set()
        self.screen = set()
        self.land = set()
        self.detours = {}
        self.blocked = set()
        self.approach = {}
        self.skip = {}

    def track(self, frame, unit, candidates):
        """After several failed attempts in guard mode, try a different building."""
        uid = unit["id"]
        pos = unit["x"], unit["y"]
        old, since, start = self.approach.get(uid, (None, frame, pos))
        if old not in candidates:
            self.approach.pop(uid, None)
        elif pos != start:
            self.approach[uid] = old, frame, pos
        elif unit["mission"] == 5 and frame - since >= 180:
            self.skip[uid, old] = frame + 720
            self.approach.pop(uid, None)

    def options(self, frame, unit, contacts):
        self.track(frame, unit, unit["captures"])
        return [contacts[t] for t in unit["captures"] if self.skip.get((unit["id"], t), 0) <= frame]

    def raid_targets(self, frame, unit):
        self.track(frame, unit, {t for t, _ in unit["targets"]})
        return unit | {"targets": [(t, slot) for t, slot in unit["targets"]
                                  if self.skip.get((unit["id"], t), 0) <= frame]}

    def approach_order(self, frame, unit, target, command="capture"):
        uid, building = unit["id"], target["id"]
        if self.approach.get(uid, (None,))[0] != building:
            self.approach[uid] = building, frame, (unit["x"], unit["y"])
        return (command, uid, building)

    def feedback(self, previous, results):
        for order, reason in zip(previous, results):
            if reason != "cannot_move" or order[0] != "move" or order[1] not in self.detours:
                continue
            self.blocked.add(tuple(order[2:]))
            self.detours.pop(order[1])

    def send(self, order, frame, interval):
        if not order:
            return []
        uid = order[1]
        prev, when = self.last.get(uid, (None, -10000))
        if prev == order and frame - when < interval:
            return []
        self.last[uid] = order, frame
        return [order]

    def ride(self, frame, own, contacts):
        """Keep one engineer by the barracks. Wait for actual boarding, then drive."""
        if not self.transport:
            return [], set()
        if self.passenger is None:
            self.passenger = next((u["id"] for u in own.values() if "captures" in u), None)
        engineer = own.get(self.passenger)
        if self.car is None and engineer:
            self.car = next((u["id"] for u in own.values() if u["name"] in ("FV", "HTK")
                             and not u.get("passengers")), None)
        car = own.get(self.car)
        aboard = bool(car and self.passenger in car.get("passengers", ()))
        if (self.loaded and not aboard or self.car and not car or
                not aboard and frame > 6800 or self.passenger and not aboard and not engineer):
            self.transport = False
            return [], set()
        reserved = {uid for uid in (self.passenger, self.car) if uid is not None}
        if not car:
            return [], reserved
        if not aboard:
            if engineer and self.car in engineer["transports"]:
                return self.send(("enter", self.passenger, self.car), frame, 420), reserved
            return [], reserved

        self.loaded = True
        if not car["controllable"] or car["mission"] == 16:  # passengers still disembarking
            return [], reserved
        prev, when = self.last.get(self.car, (None, 0))
        if prev and prev[0] == "deploy" and frame - when < 150:
            return [], reserved
        buildings = [e for e in contacts.values() if e["kind"] == "building"]
        if buildings:
            goal = min(buildings, key=lambda e: (siege_priority(e), distance(e, car)))
            point = (goal["x"], goal["y"])
        else:
            point = self.destination
        close = (car["x"]-point[0])**2 + (car["y"]-point[1])**2 <= 5**2
        stuck = prev and prev[0] == "move" and frame - when > 240 and not car["moving"]
        if car["can_deploy"] and (close or stuck or car["hp"] < self.rules[car["name"]]["hp"] / 3):
            return self.send(("deploy", self.car), frame, 180), reserved
        return self.send(("move", self.car, *point), frame, 360), reserved

    def around_guard(self, unit, target, guards, obstacle, radius):
        """Choose a visible waypoint with both legs outside all detector circles."""
        uid = unit["id"]

        def clear(p):
            xy = p["x"], p["y"]
            return xy in self.land and xy not in self.blocked and not any(
                intercepts(unit, p, g, r) or intercepts(p, target, g, r) for g, r in guards)

        old = self.detours.get(uid)
        if old and clear(old) and distance(unit, old) > 2**2:
            return old
        candidates = []
        for i in range(16):
            angle = i * tau / 16
            for offset in (3, 7):
                p = dict(x=round(obstacle["x"] + (radius + offset) * cos(angle)),
                         y=round(obstacle["y"] + (radius + offset) * sin(angle)))
                if distance(unit, p) > 2**2 and clear(p):
                    candidates.append(p)
        if candidates:
            best = min(candidates, key=lambda p: distance(unit, p)**.5 + distance(p, target)**.5)
            self.detours[uid] = best
            return best

    def spy_order(self, unit, obs, contacts, guards):
        uid = unit["id"]
        if not unit["disguise"]:
            choices = [contacts[i] for i in unit["disguises"]]
            if not choices:
                return None
            target = min(choices, key=lambda e: (self.rules[e["name"]]["detect_disguise"], distance(unit, e)))
            return ("disguise", uid, target["id"])

        training = obs["training"]
        defenses = any(e["name"] in POWERED for e in contacts.values())
        choices, guarded = [], []
        old, _ = self.last.get(uid, (None, 0))
        for target in unit["infiltrates"]:
            e = contacts[target]
            name = e["name"]
            if name in REFINERIES:
                value = 10 if obs["money"] < 1800 else 6
            elif name in POWER and defenses:
                value = 8
            elif name in FACTORIES and not training["vehicles"]:
                value = 7
            elif name in BARRACKS and not training["infantry"]:
                value = 5
            elif name in LABS and not training[LABS[name]]:
                value = 6
            else:
                continue
            underway = old == ("infiltrate", uid, target)
            priority = value - (4 if target in self.raided else 0) + (3 if underway else 0)
            score = priority - distance(unit, e)**0.5 * 0.08
            blockers = [(g, r) for g, r in guards if intercepts(unit, e, g, r)]
            if blockers:
                self.screen.update(g["id"] for g, _ in blockers)
                guarded.append((score, target, blockers))
            else:
                choices.append((score, -target))
        if choices:
            self.detours.pop(uid, None)
            return ("infiltrate", uid, -max(choices)[1])
        if any(distance(unit, g) < (radius + 2)**2 for g, radius in guards):
            return ("move", uid, self.home["x"], self.home["y"])
        for _, target, blockers in sorted(guarded, reverse=True):
            e = contacts[target]
            if any(distance(e, g) <= r*r for g, r in blockers):
                continue
            g, r = min(blockers, key=lambda item: distance(unit, item[0]))
            p = self.around_guard(unit, e, guards, g, r)
            if p:
                return ("move", uid, p["x"], p["y"])
        if guarded and old and old[0] in ("move", "infiltrate"):
            # A detector has just blocked our previous order.
            return ("stop", uid)
        if not unit["infiltrates"] and not any(
                intercepts(unit, dict(zip(("x", "y"), self.destination)), g, radius) for g, radius in guards):
            return ("move", uid, *self.destination)
        return None

    def orders(self, state, contacts):
        frame, obs = state["frame"], state["obs"]
        self.screen.clear()
        own = {u["id"]: u for u in obs["own"]}
        actions, reserved = self.ride(frame, own, contacts)
        self.raided.update(obs.get("infiltrated", ()))
        spies = [u for u in own.values() if u["controllable"] and "disguises" in u]
        if spies:
            if "survey" in state:
                self.land = {(x, y) for y, left, right, kind in state["survey"]["runs"]
                             if kind in ("land", "bridge") for x in range(left, right + 1)}
            guards = []
            for e in contacts.values():
                t = self.rules[e["name"]]
                if t["detect_disguise"]:
                    guards.append((e, t["detect_range"] or t["sight"]))
            for u in spies:
                order = self.spy_order(u, obs, contacts, guards)
                actions.extend(self.send(order, frame, 120 if u["mission"] == 5 else 600))
        return actions, reserved
