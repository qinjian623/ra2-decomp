# SPDX-License-Identifier: GPL-3.0-or-later
"""Spread conventional harvesters over ore seen by the player."""
from collections import deque

from .economy import ALLIED, SOVIET

MINERS = {ALLIED.miner, SOVIET.miner}
REFINERIES = {ALLIED.refinery, SOVIET.refinery}
GUARD, HARVEST = 5, 10


def cell(obj):
    return obj["x"], obj["y"]


def squared(a, b):
    return (a[0] - b[0]) ** 2 + (a[1] - b[1]) ** 2


def routes(land, origins, limit):
    """Conservative trip lengths. Don't cut diagonally across water or shroud."""
    steps = {p: 0 for p in origins if p in land}
    todo = deque(steps)
    while todo:
        x, y = p = todo.popleft()
        if steps[p] >= limit:
            continue
        for q in ((x-1, y), (x+1, y), (x, y-1), (x, y+1)):
            if q in land and q not in steps:
                steps[q] = steps[p] + 1
                todo.append(q)
    return steps


def terrain(survey, obs):
    land = {(x, y) for y, left, right, kind in survey["runs"] if kind in ("land", "bridge")
            for x in range(left, right + 1)}
    for enemy in obs["contacts"]:
        x, y = cell(enemy)
        radius = 15 if enemy["name"] in ("V3", "GTGCAN", "DRED", "CARRIER", "BSUB", "SCHP") else 9
        land.difference_update((x+i, y+j) for i in range(-radius, radius+1)
                               for j in range(-radius, radius+1) if i*i+j*j <= radius**2)
    docks = [cell(o) for o in obs["own"] if o["name"] in REFINERIES]
    homeward = routes(land, docks, 32)
    ore = {(x, y): amount for x, y, amount, _ in survey["ore"] if amount > 0 and (x, y) in homeward}
    return land, homeward, ore


def fields(ore):
    """Group adjoining ore cells so opposite edges aren't counted as two mines."""
    groups = {}
    for start in ore:
        if start in groups:
            continue
        todo = [start]
        groups[start] = start
        while todo:
            x, y = todo.pop()
            for i in range(x-1, x+2):
                for j in range(y-1, y+2):
                    q = i, j
                    if q in ore and q not in groups:
                        groups[q] = start
                        todo.append(q)
    return groups


class Mining:
    def __init__(self, home):
        self.home = cell(home)
        self.frame = -1
        self.sent = {}
        self.working = {}

    def refinery_target(self, state):
        """Aim a new refinery towards a field outside existing docks' coverage."""
        survey = state.get("survey")
        if not survey:
            return None
        _, trip, ore = terrain(survey, state["obs"])
        group = fields(ore)
        covered = {group[p] for p in ore if trip[p] <= 9}
        options = (p for p in ore if group[p] not in covered)
        return min(options, key=lambda p: (3 * trip[p] - ore[p], squared(p, self.home), p), default=None)

    def orders(self, state):
        survey = state.get("survey")
        if not survey or state["frame"] <= self.frame:
            return []
        self.frame = state["frame"]
        obs = state["obs"]
        miners = sorted((o for o in obs["own"] if o["name"] in MINERS), key=lambda o: o["id"])
        if obs.get("input_locked") or not miners:
            return []
        # The engine archives its last patch when unloading. Watch the first
        # vehicle before its replacement or a second refinery comes online.
        deposits = {(x, y) for x, y, amount, _ in survey["ore"] if amount > 0}
        for unit in miners:
            if unit["mission"] == HARVEST and unit.get("load") and cell(unit) in deposits:
                self.working[unit["id"]] = cell(unit)
        working, free = [], []
        for unit in miners:
            uid, pos = unit["id"], cell(unit)
            sent, destination = self.sent.get(uid, (-900, pos))
            if (unit is miners[0] or not unit["controllable"] or unit.get("capacity", 0) <= 0
                    or unit.get("load") != 0 or unit["mission"] not in (GUARD, HARVEST)
                    or pos in deposits or self.frame - sent < 900):
                working.append(self.working.get(uid, destination))
            else:
                free.append(unit)

        if not free:
            return []
        land, trip, ore = terrain(survey, obs)
        if not ore:
            return []
        group = fields(ore)
        occupied = {cell(u) for u in obs["own"]}
        reserved = [min(ore, key=lambda p: squared(p, last)) for last in working]
        orders = []
        for unit in free:
            outward = routes(land, [cell(unit)], 30)
            used = {group[q] for q in reserved}
            options = (p for p in ore if p in outward and trip[p] <= 24 and p not in occupied
                       and all(squared(p, q) >= 6**2 for q in reserved))
            target = min(options, key=lambda p: (group[p] in used, 2 * trip[p] + outward[p] - ore[p] // 3, p),
                         default=None)
            if target is None:
                continue
            uid = unit["id"]
            reserved.append(target)
            if unit["mission"] == HARVEST:
                # A miner leaving a refinery can already be driving through
                # this deposit. Avoid a redundant click on the adjacent cell.
                if squared(cell(unit), target) <= 2:
                    continue
                if uid in self.working and squared(self.working[uid], target) <= 4**2:
                    continue
            # A queued click may fail to reach its destination. Only a later
            # observation of ore being gathered confirms this assignment.
            self.working.pop(uid, None)
            self.sent[uid] = self.frame, target
            orders.append(("harvest", uid, *target))
        return orders
