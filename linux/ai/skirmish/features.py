# SPDX-License-Identifier: GPL-3.0-or-later
"""Fixed-size player observations and a masked menu of single Battle orders.

Import this module only for the optional Gymnasium SDK. Coordinates are raw
engine cells. Slots in features are 1-based: zero means absent, and slot s
refers to matrix row s-1. A candidate's row *is* its discrete action, with
row zero reserved for waiting. No world labels are used.
"""
from collections import deque
from itertools import chain, islice

from gymnasium import spaces
import numpy as np

from .game import PROBE_BATCH, identifier, number


VERBS = ("noop", "deploy", "stop", "move", "attack_move", "attack", "harvest", "enter",
         "capture", "disguise", "infiltrate", "produce", "place", "place_near", "cancel_ready")
KINDS = ("", "building", "infantry", "aircraft", "vehicle", "harvester", "mcv")
COUNTRIES = ("", "Americans", "Alliance", "French", "Germans", "British", "Africans",
             "Arabs", "Confederation", "Russians", "YuriCountry")
HEALTH = ("", "red", "yellow", "green")
FACTORIES = ("building", "defense", "unit", "infantry", "naval", "aircraft")
TRAINING = ("infantry", "vehicles", "allied", "soviet", "yuri")

STATS = ("frame", "money", "power", "drain", "input_locked", "queue_full", "width", "height",
         "spawn_x", "spawn_y", "other_x", "other_y", "player", "enemy", "fog", "ready",
         *("busy_" + k for k in FACTORIES), *("training_" + k for k in TRAINING),
         "own_dropped", "contacts_dropped", "actions_truncated")
_UNIT = ("id", "type", "kind", "x", "y", "max_hp", "armor", "cost", "speed", "naval")
OWN = (*_UNIT, "hp", "mission", "armed", "controllable", "can_deploy", "deployed", "veteran",
       "elite", "reload", "ammo", "load", "capacity", "target_slot", "passengers", "disguise")
CONTACTS = (*_UNIT, "health", "airborne", "infiltrated")
CANDIDATES = ("verb", "own_slot", "contact_slot", "transport_slot", "x", "y", "own_type",
              "target_type", "product_type", "product_kind", "cost")
MAP = ("unexplored", "fog", "visible", "land", "water", "bridge", "blocked",
       "ore_amount", "ore_types", "own", "contacts")

_DIRECTIONS = ((1, 0), (0, 1), (-1, 0), (0, -1), (1, 1), (-1, 1), (-1, -1), (1, -1))
_DIRECTED = ("attack", "capture", "disguise", "infiltrate")
_PRODUCTION = ("produce", "place", "place_near", "cancel_ready")


def _slots(keys, previous, limit):
    """Retain surviving slots even if other objects disappear or change order."""
    selected = list(islice(keys, limit))
    slots = {key: previous[key] for key in selected if key in previous}
    occupied = set(slots.values())
    free = (s for s in range(1, limit + 1) if s not in occupied)
    for key in selected:
        if key not in slots:
            slots[key] = next(free)
    return slots


def _interleave(*streams):
    # Don't compute every unit's next command if the menu fills mid-round.
    pending = deque(map(iter, streams))
    while pending:
        stream = pending.popleft()
        item = next(stream, None)
        if item is not None:
            yield item
            pending.append(stream)


def _unique(orders):
    seen = set()
    for order in orders:
        if order not in seen:
            seen.add(order)
            yield order


def _menu(offered, validate, limit):
    """Keep the first legal commands, with a bound on expensive native probes."""
    orders = _unique(offered)
    if validate is None:
        return list(islice(orders, limit)), next(orders, None) is not None
    # Bound rejected work too, e.g. when no mine on a large board is reachable.
    budget = max(64, 2 * limit)
    size = min(PROBE_BATCH, limit)
    accepted = []
    while budget and len(accepted) < limit:
        batch = list(islice(orders, min(size, budget)))
        if not batch:
            break
        budget -= len(batch)
        legal = tuple(validate(batch))
        if len(legal) != len(batch) or any(type(b) not in (bool, np.bool_) for b in legal):
            raise ValueError("Expected one boolean per candidate")
        accepted.extend(o for o, valid in zip(batch, legal, strict=True) if valid)
        # If a small menu hits a series of rejections, avoid one IPC per slot.
        rejected = len(batch) - sum(legal)
        size = min(PROBE_BATCH, max(limit - len(accepted), 2 * rejected))
    truncated = len(accepted) > limit or next(orders, None) is not None
    return accepted[:limit], truncated


def _can_load(unit):
    return unit.get("capacity", 0) > unit.get("load", 0)


def _code(table, name):
    return table.index(name) if name in table else 0


class BattleFeatures:
    """One encoder per player. Call reset(match, arsenal) at every new game.

    Type IDs index type_names. Pass a shared vocabulary (sequence of public
    rules names without padding) for training across different rules catalogs.
    With no override the vocabulary is sorted from the current game's arsenal.
    Type zero represents padding and missing catalog entries.

    Supply a fresh player survey at every decision. Map channels pool presence
    in each bin; ore_amount is the maximum load, ore_types a bit mask. At
    map_size=512 there is no pooling. The public (x,y) coordinate maps to
    map[:, y * map_size // extent, x * map_size // extent].
    """

    def __init__(self, *, max_own=128, max_contacts=128, max_actions=512, map_size=64,
                 vocabulary=None):
        self.max_own = number(max_own, 1, 65536, "max_own")
        self.max_contacts = number(max_contacts, 1, 65536, "max_contacts")
        self.max_actions = number(max_actions, 2, 65536, "max_actions")
        self.map_size = number(map_size, 1, 512, "map_size")
        self._vocabulary = None if vocabulary is None else tuple(vocabulary)
        if self._vocabulary is not None and (
                len(set(self._vocabulary)) != len(self._vocabulary)
                or any(not isinstance(k, str) or not k for k in self._vocabulary)):
            raise ValueError("vocabulary must contain distinct non-empty rules names")

        def matrix(*shape):
            return spaces.Box(-(2**31), 2**31 - 1, shape=shape, dtype=np.int32)

        self.action_space = spaces.Discrete(max_actions)
        self.observation_space = spaces.Dict({
            "stats": matrix(len(STATS)),
            "own": matrix(max_own, len(OWN)),
            "contacts": matrix(max_contacts, len(CONTACTS)),
            "map": spaces.Box(0, 255, (len(MAP), map_size, map_size), dtype=np.uint8),
            "candidates": matrix(max_actions, len(CANDIDATES)),
            "action_mask": spaces.MultiBinary(max_actions),
        })
        self._match = None
        self._clear()

    def _clear(self):
        self._own, self._contacts, self._orders = {}, {}, {}
        self.candidates = ((),) + (None,) * (self.max_actions - 1)

    def reset(self, match, arsenal):
        self._clear()
        self._match = None
        names = self._vocabulary if self._vocabulary is not None else sorted(arsenal)
        self.type_names = ("", *names)
        self._types = {name: i for i, name in enumerate(self.type_names)}
        if any(k not in self._types for k in arsenal):
            raise ValueError("vocabulary does not cover the public arsenal")
        self._catalog = arsenal
        # Cell coordinates span the entire tilted map, not just size[0].
        w, h = match["size"]
        self.extent = min(512, number(w, 1, 512, "width") + number(h, 1, 512, "height"))
        self._bin = [v * self.map_size // self.extent for v in range(self.extent)]
        self._match = match

    def _blank(self):
        result = {k: np.zeros(space.shape, dtype=space.dtype)
                  for k, space in self.observation_space.spaces.items()}
        result["action_mask"][0] = 1
        return result

    def empty(self):
        """A fresh, fully padded terminal observation. Invalidate all old orders."""
        self._clear()
        return self._blank()

    def action_masks(self):
        return np.fromiter((a is not None for a in self.candidates), bool, self.max_actions)

    def decode(self, action):
        """Translate an unmasked index in the most recent snapshot to a Battle batch."""
        if isinstance(action, np.ndarray) and action.shape == ():
            action = action.item()
        if isinstance(action, np.integer):
            action = int(action)
        order = self.candidates[number(action, 0, self.max_actions - 1, "action")]
        if order is None:
            raise ValueError("Action is masked in this observation")
        return [order] if order else []

    def _type(self, name):
        return self._types.get(name, 0)

    def _unit(self, obj):
        name = obj["name"]
        spec = self._catalog.get(name, {})
        return (obj["id"], self._type(name), _code(KINDS, obj.get("kind", spec.get("kind"))),
                obj["x"], obj["y"], spec.get("hp", 0), spec.get("armor", 0), spec.get("cost", 0),
                spec.get("speed", 0), spec.get("naval", False))

    def _survey(self, grid, survey):
        # Keep exact visibility for order checks even when several cells pool
        # into one output bin. Iterate runs, never all 512*512 board cells.
        visible = np.zeros((self.extent, self.extent), dtype=np.uint8)
        ix = self._bin
        spread = self.map_size > self.extent
        for y, left, right, level in survey.get("sight", ()):
            visible[y, left:right+1] = level + 1
            columns = ix[left:right+1] if spread else slice(ix[left], ix[right]+1)
            grid[level, ix[y], columns] = 1
        for y, left, right, surface in survey.get("runs", ()):
            columns = ix[left:right+1] if spread else slice(ix[left], ix[right]+1)
            if "sight" not in survey:  # Legacy visible-only surveys.
                visible[y, left:right+1] = 3
                grid[2, ix[y], columns] = 1
            elif visible[y, left:right+1].min() != 3:
                continue  # Never render stale terrain through a new fog mask.
            grid[MAP.index(surface), ix[y], columns] = 1
        ore = []
        for x, y, amount, kind in survey.get("ore", ()):
            if amount <= 0 or visible[y, x] != 3:
                continue
            row, col = ix[y], ix[x]
            grid[7, row, col] = min(255, max(amount, int(grid[7, row, col])))
            grid[8, row, col] |= 1 << min(kind, 7)
            ore.append((x, y))
        return visible, ore

    def _production(self, prod, survey, visible, checked):
        ready = prod.get("ready")
        if ready:
            if prod.get("can_place", True):
                yield ("place",)
                x, y = self._match["spawn"]
                for dx, dy in _DIRECTIONS:
                    a, b = x + 6 * dx, y + 6 * dy
                    if 0 <= a < self.extent and 0 <= b < self.extent and visible[b, a] == 3:
                        yield ("place_near", a, b)
            if prod.get("can_cancel", checked):
                yield ("cancel_ready",)
        for name in sorted(prod.get("available", ())):
            spec = self._catalog.get(name, {})
            if spec.get("naval") and spec.get("kind") == "building" and name not in survey.get("sites", {}):
                continue
            try:
                identifier(name)
            except ValueError:
                continue
            yield ("produce", name)

    def _moves(self, obj, visible):
        if obj.get("deployed") or not obj.get("can_move", True):
            return
        x, y = obj["x"], obj["y"]
        near = ((x + dx * distance, y + dy * distance)
                for distance in (6, 1) for dx, dy in _DIRECTIONS)
        for a, b in chain((self._match["other_spawn"], self._match["spawn"]), near):
            if (a, b) == (x, y) or not (0 <= a < self.extent and 0 <= b < self.extent and visible[b, a]):
                continue
            # Unknown ground is a legitimate scout destination. Never use its
            # terrain, hidden objects, or a world label to select moves.
            yield ("move", obj["id"], a, b)
            if obj.get("can_attack_move", False):
                yield ("attack_move", obj["id"], a, b)

    def _orders_for(self, obj, visible, ore, coords):
        uid = obj["id"]
        if obj.get("can_deploy"):
            yield ("deploy", uid)
        for key, verb in (("captures", "capture"), ("disguises", "disguise"),
                          ("infiltrates", "infiltrate"), ("transports", "enter")):
            slots = self._own if verb == "enter" else self._contacts
            for target in sorted(obj.get(key, ())):
                if target in slots:
                    yield (verb, uid, target)
        attacks = (("attack", uid, target) for target, _ in sorted(obj.get("targets", ()))
                   if target in self._contacts)
        deposits = ()
        if _can_load(obj):
            if coords is None:
                deposits = sorted(ore, key=lambda p: ((p[0]-obj["x"])**2 + (p[1]-obj["y"])**2, p))
            else:
                # Same tie break as Python's (distance², (x, y)). Board
                # coordinates are <= 511, so int32 squared distances fit.
                xs, ys = coords
                ranks = np.lexsort((ys, xs, (xs-obj["x"])**2 + (ys-obj["y"])**2))
                deposits = (ore[i] for i in ranks)
        harvests = (("harvest", uid, int(x), int(y)) for x, y in deposits)
        yield from _interleave(attacks, harvests, self._moves(obj, visible), [("stop", uid)])

    def _proposals(self, prod, survey, own, visible, ore, checked):
        production = self._production(prod, survey, visible, checked)
        # Leave room for unit orders even when the action budget is small.
        yield from islice(production, max(1, self.max_actions // 4))
        units = [own[uid] for uid in sorted(self._own) if own[uid].get("controllable")]
        coords = None
        if len(ore) >= 256 and sum(map(_can_load, units)) >= 2:
            coords = np.asarray(ore, dtype=np.int32).T
        streams = [self._orders_for(o, visible, ore, coords) for o in units]
        yield from _interleave(production, *streams)

    def _describe(self, order, own, contacts, ready):
        verb = order[0]
        actor = target = transport = x = y = source_type = target_type = 0
        product = None
        if verb in _PRODUCTION:
            product = order[1] if verb == "produce" else ready
        else:
            actor = self._own[order[1]]
            source_type = self._type(own[order[1]]["name"])
        if verb in _DIRECTED:
            target = self._contacts[order[2]]
            target_type = self._type(contacts[order[2]]["name"])
        elif verb == "enter":
            transport = self._own[order[2]]
            target_type = self._type(own[order[2]]["name"])
        elif verb in ("move", "attack_move", "harvest", "place_near"):
            x, y = order[-2:]
        spec = self._catalog.get(product, {})
        return (VERBS.index(verb), actor, target, transport, x, y, source_type, target_type,
                self._type(product), _code(KINDS, spec.get("kind")), spec.get("cost", 0))

    def encode(self, state, *, validate=None):
        """Encode a single snapshot, masking every rejected command before returning.

        validate(commands) may be called multiple times with up to 512
        candidates (PROBE_BATCH) per call. Return one boolean per command
        in order without advancing the game. Battle.step and BattlePair.step
        accept up to 64 actual orders per player per step.

        actions_truncated marks an incomplete menu when the action or probe
        budget is reached. Without validation only player-visible prerequisites
        are checked and the game can reject a click.
        """
        if self._match is None:
            raise RuntimeError("Call reset(match, arsenal) before encode()")
        if state.get("result", "running") != "running":
            return self.empty()
        # Do not allow old orders to be emitted after a failed refresh.
        self.candidates = ((),) + (None,) * (self.max_actions - 1)
        result = self._blank()
        match, obs = self._match, state["obs"]
        prod, survey = state.get("production", {}), state.get("survey", {})
        own = {o["id"]: o for o in obs["own"]}
        contacts = {o["id"]: o for o in obs["contacts"]}
        priority = sorted(own, key=lambda uid: (not own[uid].get("controllable"), uid))
        self._own = _slots(priority, self._own, self.max_own)
        self._contacts = _slots(sorted(contacts), self._contacts, self.max_contacts)
        grid = result["map"]
        visible, ore = self._survey(grid, survey)
        for channel, units in ((9, own), (10, contacts)):
            for obj in units.values():
                grid[channel, self._bin[obj["y"]], self._bin[obj["x"]]] = 1
        for uid, slot in self._own.items():
            o = own[uid]
            result["own"][slot-1] = (*self._unit(o), o.get("hp", 0), o.get("mission", 0),
                                     o.get("armed", False), o.get("controllable", False),
                                     o.get("can_deploy", False), o.get("deployed", False),
                                     o.get("veteran", False), o.get("elite", False), o.get("reload", 0),
                                     o.get("ammo", -1), o.get("load", 0), o.get("capacity", 0),
                                     self._contacts.get(o.get("target"), 0), len(o.get("passengers", ())),
                                     self._type(o.get("disguise")))
        infiltrated = set(obs.get("infiltrated", ()))
        for uid, slot in self._contacts.items():
            o = contacts[uid]
            result["contacts"][slot-1] = (*self._unit(o), _code(HEALTH, o.get("health")),
                                          o.get("airborne", False), uid in infiltrated)

        locked, full = obs.get("input_locked", False), obs.get("queue_full", False)
        proposals, truncated = [], False
        if not locked and not full:
            offered = self._proposals(prod, survey, own, visible, ore, validate is not None)
            proposals, truncated = _menu(offered, validate, self.max_actions - 1)
        self._orders = _slots(proposals, self._orders, self.max_actions - 1)
        candidates = [()] + [None] * (self.max_actions - 1)
        ready = prod.get("ready")
        for order, row in self._orders.items():
            candidates[row] = order
            result["action_mask"][row] = 1
            result["candidates"][row] = self._describe(order, own, contacts, ready)
        result["stats"][:] = (
            state["frame"], obs.get("money", 0), obs.get("power", 0), obs.get("drain", 0), locked, full,
            *match["size"], *match["spawn"], *match["other_spawn"], _code(COUNTRIES, match.get("player")),
            _code(COUNTRIES, match.get("enemy")), match.get("fog", False), self._type(ready),
            *(self._type(prod.get("busy", {}).get(k)) for k in FACTORIES),
            *(obs.get("training", {}).get(k, False) for k in TRAINING),
            len(own) - len(self._own), len(contacts) - len(self._contacts), truncated,
        )
        self.candidates = tuple(candidates)
        return result
