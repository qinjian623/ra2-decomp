# SPDX-License-Identifier: GPL-3.0-or-later
"""Use play(..., policy=Rendezvous) with the standalone ra2skirmish SDK."""
from math import dist

from .commander import Commander


def position(unit):
    return unit["x"], unit["y"]


def nearby_land(point, survey, avoid, previous):
    """Keep a valid waypoint, otherwise choose known land near the infantry."""
    x, y = point
    cells = ((i, j) for j, left, right, kind in survey["runs"]
             if kind == "land" and abs(j - y) <= 6
             for i in range(max(left, x - 6), min(right, x + 6) + 1))
    return min((p for p in cells if p not in avoid and dist(point, p) <= 6),
               key=lambda p: (p != previous, dist(point, p), p), default=None)


class Rendezvous(Commander):
    """Route only Yuri's starting Lasher tanks via one fixed infantry waypoint.

    Use functools.partial(Rendezvous, enabled=False) for a matched control.
    The map, opponent, production plan and opening clocks do not select the route.
    """

    def __init__(self, match, *, arsenal, enabled=True, tank_delay=None):
        super().__init__(match, arsenal=arsenal, tank_delay=tank_delay)
        self.enabled = enabled and match["player_side"] == "ThirdSide"
        self.tanks = None
        self.scouts = set()
        self.anchor = self.waypoint = None
        self.deadline = None
        self.rejected = set()

    def decide(self, state):
        if self.enabled:
            self.prepare(state)
        return super().decide(state)

    def prepare(self, state):
        frame, obs = state["frame"], state["obs"]
        if self.tanks is None:
            # The first snapshot is normally input-locked. Record IDs before
            # the production queues can add reinforcements.
            self.tanks = {u["id"] for u in obs["own"] if u["name"] == "LTNK"}
            self.scouts = {u["id"] for u in obs["own"] if u["name"] == "INIT"}
        if not self.tanks or frame < self.opening + self.tank_delay:
            return
        self.tanks.intersection_update(u["id"] for u in obs["own"] if u["name"] == "LTNK")
        if self.deadline is not None and frame >= self.deadline:
            self.tanks.clear()
            return
        if obs["input_locked"] or not self.tanks:
            return

        if self.anchor is None:
            group = [u for u in obs["own"] if u["id"] in self.scouts and u["name"] == "INIT"]
            if not group:
                self.tanks.clear()
                return

            def rank(u):
                p = position(u)
                neighbors = sum(dist(position(v), p) <= 6 for v in group)
                return -neighbors, dist(p, self.destination), u["id"]

            self.anchor = position(min(group, key=rank))
            self.deadline = frame + 420
        for order, reason in zip(self.previous, state.get("orders", ())):
            if (reason in ("cannot_move", "out_of_bounds", "not_visible")
                    and order[0] == "move" and order[1] in self.tanks
                    and order[2:] == self.waypoint):
                self.rejected.add(self.waypoint)

        survey = state.get("survey", self.terrain)
        if not survey or len(self.rejected) > 1:
            self.tanks.clear()
            return
        buildings = {position(u) for u in obs["own"] + obs["contacts"] if u["kind"] == "building"}
        avoid = self.rejected | buildings
        if self.waypoint is None or self.waypoint in avoid or "survey" in state:
            self.waypoint = nearby_land(self.anchor, survey, avoid, self.waypoint)
            if self.waypoint is None:
                self.tanks.clear()

    def combat(self, frame, unit, contacts, rally):
        order = super().combat(frame, unit, contacts, rally)
        uid = unit["id"]
        if self.tanks and order and order[0] == "attack":
            self.tanks.discard(uid)
        if not self.waypoint or uid not in self.tanks:
            return order
        # Replace just the ordinary forward move, before Commander's throttle.
        # Combat, arrival and the timeout permanently release this tank.
        if order != ("move", uid, *self.destination) or dist(position(unit), self.waypoint) <= 3:
            self.tanks.discard(uid)
            return order
        return ("move", uid, *self.waypoint)
