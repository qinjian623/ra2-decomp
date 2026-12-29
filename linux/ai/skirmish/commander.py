# SPDX-License-Identifier: GPL-3.0-or-later
"""An example commander for the installed two-player Battle mode."""
from .economy import ALLIED, SIDES, SOVIET, YURI, build
from .maneuvers import Maneuvers
from .mining import Mining
from .operations import Operations
from .support import Support
from .tactics import Tactics, YARDS, distance, siege_priority

GUARD = 5


class Commander:
    def __init__(self, match, *, arsenal, tank_delay=None, strategy="auto"):
        if strategy not in ("auto", "combined", "covert"):
            raise ValueError("Expected auto, combined or covert strategy")
        self.strategy = strategy
        self.tactics = Tactics(arsenal)
        self.army = SIDES[match["player_side"]]
        self.opening = 540 if self.army == YURI else 0
        self.research = 4300
        self.destination = tuple(match["other_spawn"])
        self.home = dict(zip(("x", "y"), match["spawn"]))
        if tank_delay is None:
            tank_delay = 900 if self.army == ALLIED and match.get("enemy_side") == "ThirdSide" else 780
        self.tank_delay = tank_delay
        self.last = {}
        self.switched = {}
        self.retry_deploy = {}
        self.release_until = 0
        self.engineers = 2
        self.spies = 3 if strategy == "covert" else 1
        self.support = Support(arsenal, self.home, self.destination, combined=strategy == "combined")
        self.operations = Operations(arsenal, self.home, self.destination, strategy == "covert" and self.army != YURI)
        self.mining = Mining(self.home)
        self.maneuvers = Maneuvers(self.home, self.destination, self.army == SOVIET or strategy == "combined")
        self.terrain = None
        self.placing = None
        self.previous = []

    def capture(self, frame, unit, contacts, assigned):
        """Approach behind the first wave and split up at the enemy base."""
        targets = self.operations.options(frame, unit, contacts)
        if not targets:
            if unit["captures"]:
                return None
            return ("move", unit["id"], *self.destination) if frame >= 820 else None
        target = min(targets, key=lambda e: (e["id"] in assigned, siege_priority(e), distance(unit, e)))
        assigned.add(target["id"])
        return self.operations.approach_order(frame, unit, target)

    def combat(self, frame, unit, contacts, rally):
        uid = unit["id"]
        if unit["name"] in ("YURI", "YURIPR") and unit["controlled"]:
            # Changing targets releases the captive. Move its controller to safety.
            if distance(unit, self.home) > 8**2:
                return ("move", uid, self.home["x"], self.home["y"])
            return None
        # An empty target list can mean the soldier is still unfolding.
        # Let it finish, and stay in cover while the gun is firing.
        ready = frame - self.switched.get(uid, -1000) >= 48
        if ready and frame >= self.retry_deploy.get(uid, 0) and self.tactics.deploy(unit, contacts.values()):
            self.switched[uid] = frame
            return ("deploy", uid)
        battery = self.support.suppress(unit, contacts)
        if battery is not None:
            return ("attack", uid, battery)
        if self.operations.screen and unit["name"] in ("E1", "SNIPE", "GHOST", "TANY", "VIRUS"):
            weapons = self.tactics.weapons[unit["name"], unit["elite"]]
            for target, slot in unit["targets"]:
                gun = weapons.get(slot)
                if target in self.operations.screen and gun and contacts[target]["kind"] == "infantry":
                    d = distance(unit, contacts[target])
                    if gun["min_range"]**2 <= d <= gun["range"]**2:
                        return ("attack", uid, target)
        target = self.tactics.target(unit, contacts)
        if target:
            if unit["name"] in ("MTNK", "HTNK", "LTNK") and target["kind"] == "infantry":
                # These guns struggle against infantry. Leave them to the
                # accompanying riflemen and hit the construction yard first.
                buildings = [contacts[idx] for idx, _ in unit["targets"] if contacts[idx]["kind"] == "building"
                             and distance(unit, contacts[idx]) < 13**2]
                if buildings:
                    target = min(buildings, key=lambda e: (e["name"] not in YARDS, distance(unit, e)))
            return ("attack", uid, target["id"])
        if self.tactics.too_close(unit, contacts):
            # A launcher inside its minimum range needs space, not another
            # move order toward the same building.
            return ("move", uid, self.home["x"], self.home["y"])
        if unit["deployed"]:
            shot = unit.get("last_shot", -1)
            if not ready or not unit["can_deploy"] or (shot >= 0 and frame - shot < 48):
                return None
            if shot < self.switched.get(uid, -1):
                # Tile distance can look sufficient at a tall building or a
                # ramp even when the deployed gun has no legal firing angle.
                self.retry_deploy[uid] = frame + 360
            self.switched[uid] = frame
            return ("deploy", uid)
        if rally and distance(unit, self.home) < 14**2 and uid not in self.last:
            return None
        if frame < self.opening or unit["kind"] == "vehicle" and frame < self.opening + self.tank_delay:
            return None
        structures = [e for e in contacts.values() if e["kind"] == "building"]
        if structures:
            goal = min(structures, key=lambda e: distance(unit, e))
            return ("move", uid, goal["x"], goal["y"])
        return ("move", uid, *self.destination)

    def place(self, state):
        building = state["production"]["ready"]
        if self.placing == building and "no_site" in state.get("orders", ()):
            self.placing = None
            return ("cancel_ready",)
        self.placing = building
        if building == self.army.refinery and self.army != YURI:
            field = self.mining.refinery_target(state)
            if field:
                return ("place_near", *field)
        if (self.strategy == "combined" and "survey" in state and building != self.army.dock and
                not any(o["name"] == self.army.dock for o in state["obs"]["own"])):
            # Extend the edge of the base toward a scouted coast. The game
            # still checks the entire footprint, proximity and vehicle exits.
            water = [(x, y) for y, left, right, kind in state["survey"]["runs"]
                     if kind == "water" for x in range(left, right + 1)]
            if len(water) >= 24:
                hx, hy = self.home["x"], self.home["y"]
                d, x, y = min(((x-hx)**2 + (y-hy)**2, x, y) for x, y in water)
                if d <= 24**2:
                    return ("place_near", x, y)
        return ("place",)

    def decide(self, state):
        obs, frame = state["obs"], state["frame"]
        self.support.feedback(self.previous, state.get("orders", ()))
        self.operations.feedback(self.previous, state.get("orders", ()))
        self.previous = []
        if obs["input_locked"]:
            return []
        if "survey" in state:
            self.terrain = state["survey"]
        contacts = {u["id"]: u for u in obs["contacts"]}
        special, reserved = self.operations.orders(state, contacts)
        support = self.support.orders(state, self.terrain)
        orders = build(self.army, obs, state["production"], frame >= self.research, self.tactics.rules,
                       recruit=self.engineers > 0 and frame <= 3300, strategy=self.strategy,
                       sites=state.get("survey", {}).get("sites", ()),
                       need_transport=self.operations.transport,
                       want_spy=self.spies > 0 and (bool(contacts) or self.strategy == "covert"))
        actions = []
        for cmd in orders:
            if cmd[0] == "produce":
                if cmd[1].endswith("ENGINEER"):
                    self.engineers -= 1
                if cmd[1] == "SPY":
                    self.spies -= 1
            actions.append(self.place(state) if cmd[0] == "place" else cmd)
        actions.extend(special)
        actions.extend(self.mining.orders(state))
        actions.extend(support)

        force = [u for u in obs["own"] if u["controllable"] and u["armed"] and u["id"] not in reserved
                 and "captures" not in u and "disguises" not in u and not self.support.handles(u)
                 and u["kind"] in ("infantry", "vehicle") and u["name"] not in ("SMIN", "SLAV")
                 and not self.tactics.rules.get(u["name"], {}).get("naval")]
        away = sum(distance(u, self.home) >= 14**2 for u in force)
        tanks = sum(u["kind"] == "vehicle" for u in force)
        if tanks >= 5 or away >= 6:
            self.release_until = frame + 360
        rally = (frame > 2300 and frame > self.release_until and
                 any(o["name"] == self.army.factory for o in obs["own"]))
        engineers = [u for u in obs["own"] if u["controllable"] and "captures" in u and u["id"] not in reserved]
        assigned = set()
        for unit in force + engineers:
            uid = unit["id"]
            if "captures" in unit:
                action = self.capture(frame, unit, contacts, assigned)
                delay = 60 if unit["mission"] == GUARD else 3600
            else:
                order = self.combat(frame, unit, contacts, rally)
                action = self.maneuvers.adjust(frame, unit, order, contacts, force, self.tactics.rules)
                delay = 36 if unit["mission"] == GUARD else 180
            if not action:
                continue
            old, sent = self.last.get(uid, (None, -1000))
            if old == action and frame - sent < delay:
                continue
            if len(actions) >= 64:
                break
            self.last[uid] = action, frame
            actions.append(action)
        self.previous = actions[:64]
        return self.previous
