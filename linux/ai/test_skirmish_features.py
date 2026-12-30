# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthetic player snapshots only. No game, data files or policy required."""
from copy import deepcopy
from importlib.util import find_spec
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
RL = find_spec("gymnasium") and find_spec("numpy")
if RL:
    import numpy as np
    from linux.ai.skirmish.features import BattleFeatures, CANDIDATES, CONTACTS, MAP, OWN, STATS, VERBS
    from linux.ai.skirmish.game import Battle, encode


MATCH = dict(size=[20, 24], player="Russians", enemy="Americans",
             spawn=[16, 16], other_spawn=[30, 30], fog=True)
ARSENAL = {
    "MCV": dict(kind="mcv", hp=1000), "HARV": dict(kind="harvester", cost=1400),
    "ENG": dict(kind="infantry"), "SPY": dict(kind="infantry"),
    "TANK": dict(kind="vehicle", hp=400, cost=900), "IFV": dict(kind="vehicle"),
    "GI": dict(kind="infantry", hp=125), "YARD": dict(kind="building", naval=True),
    "POWER": dict(kind="building", cost=800),
}


def unit(uid, name, **fields):
    return dict(id=uid, x=16, y=16, name=name, kind=ARSENAL[name]["kind"], hp=100,
                controllable=True, can_move=True) | fields


def snapshot():
    own = [unit(4, "MCV", can_deploy=True), unit(7, "ENG", captures=[94], transports=[20]),
           unit(10, "HARV", load=1, capacity=30), unit(11, "SPY", disguises=[88], infiltrates=[94]),
           unit(20, "IFV", passengers=[17], can_move=False),
           unit(90, "TANK", target=88, targets=[[88, 1], [94, 0]], can_attack_move=True)]
    contacts = [dict(id=88, x=18, y=16, name="GI", health="red"),
                dict(id=94, x=19, y=14, name="POWER", health="green")]
    obs = dict(own=own, contacts=contacts, money=1500, training={"infantry": True}, infiltrated=[94])
    production = dict(ready="POWER", available=["YARD", "TANK"], busy={"infantry": "SPY"})
    survey = dict(sight=[[y, 10, 22, 2] for y in range(10, 23)] + [[30, 25, 28, 1], [30, 29, 32, 0]],
                  runs=[[y, 10, 22, "land"] for y in range(10, 23)],
                  ore=[[15, 16, 12, 0], [16, 16, 3, 1]], sites={})
    return dict(frame=64, result="running", obs=obs, survey=survey, production=production)


@unittest.skipUnless(RL, "Install the optional Gymnasium SDK")
class BattleFeaturesTests(unittest.TestCase):
    def setUp(self):
        self.f = BattleFeatures(map_size=44)
        self.f.reset(MATCH, ARSENAL)

    def test_commands_reference_current_actor_target_and_type(self):
        state = snapshot()
        original = deepcopy(state)
        obs = self.f.encode(state, validate=lambda orders: np.ones(len(orders), bool))
        self.assertEqual(original, state)
        self.assertTrue(self.f.observation_space.contains(obs))
        self.assertEqual(self.f.decode(0), [])
        self.assertTrue(self.f.action_masks()[0])
        np.testing.assert_array_equal(obs["action_mask"], self.f.action_masks())
        self.assertEqual({o[0] for o in self.f.candidates if o}, set(VERBS[1:]))
        for i, order in enumerate(self.f.candidates):
            if not order:
                continue
            self.assertEqual(self.f.decode(np.int64(i)), [order])
            self.assertEqual(encode(order), " ".join(map(str, order)))
            row = dict(zip(CANDIDATES, obs["candidates"][i], strict=True))
            self.assertEqual(VERBS[row["verb"]], order[0])
            if row["own_slot"]:
                actor = dict(zip(OWN, obs["own"][row["own_slot"]-1], strict=True))
                self.assertEqual(actor["id"], order[1])
                self.assertEqual(actor["type"], row["own_type"])
            if row["contact_slot"]:
                contact = dict(zip(CONTACTS, obs["contacts"][row["contact_slot"]-1], strict=True))
                self.assertEqual(contact["id"], order[2])
                self.assertEqual(contact["type"], row["target_type"])
            if order[0] == "enter":
                vehicle = obs["own"][row["transport_slot"]-1]
                self.assertEqual(vehicle[OWN.index("id")], order[2])
            if order[0] == "produce":
                self.assertEqual(self.f.type_names[row["product_type"]], order[1])
                self.assertEqual(row["cost"], 900)
        stats = dict(zip(STATS, obs["stats"], strict=True))
        self.assertEqual(self.f.type_names[stats["busy_infantry"]], "SPY")
        self.assertEqual(stats["training_infantry"], 1)
        self.assertNotIn(("produce", "YARD"), self.f.candidates)
        self.assertNotIn(("move", 20, 30, 30), self.f.candidates)
        self.assertIn(("move", 4, 30, 30), self.f.candidates)
        self.assertIn(("harvest", 10, 15, 16), self.f.candidates)

    def test_mask_includes_only_accepted_orders_and_cannot_be_tampered_with(self):
        state = snapshot()
        state["survey"]["sites"]["YARD"] = [11, 11]
        mask = self.f.encode(state, validate=lambda orders: [o == ("produce", "YARD") for o in orders])
        self.assertEqual(self.f.action_masks().sum(), 2)
        self.assertIn(("produce", "YARD"), self.f.candidates)
        mask["action_mask"].fill(1)
        self.f.action_masks().fill(True)
        self.assertEqual(self.f.action_masks().sum(), 2)
        self.assertEqual(self.f.decode(np.array(0)), [])
        for bad in (-1, 512, 1.2, True, np.bool_(True), np.array([0]), self.f.candidates.index(None)):
            with self.subTest(bad=bad), self.assertRaises(ValueError):
                self.f.decode(bad)
        for bad in ([], [True], [0] * 512, ["yes"] * 512):
            with self.assertRaises(ValueError):
                self.f.encode(state, validate=lambda orders, result=bad: result)
            self.assertEqual(self.f.action_masks().sum(), 1)
        with self.assertRaises(ValueError):
            self.f.encode(state, validate=lambda orders: [1] * len(orders))

    def test_validation_callback_batches_preserve_candidate_order(self):
        state = snapshot()
        state["obs"]["own"] = [unit(uid, "TANK", can_attack_move=True) for uid in range(1, 33)]
        batches = []

        def validate(orders):
            batches.append(orders)
            return [True] * len(orders)

        # Slot zero is reserved for waiting and never sent for validation.
        for size, expected in ((512, [511]), (1024, [512, 511])):
            with self.subTest(max_actions=size):
                f = BattleFeatures(max_actions=size)
                f.reset(MATCH, ARSENAL)
                batches.clear()
                f.encode(state, validate=validate)
                self.assertEqual(list(map(len, batches)), expected)
                self.assertEqual(f.decode(0), [])
                self.assertEqual(f.candidates[1:], tuple(cmd for batch in batches for cmd in batch))

    def test_sdk_batches_probes_without_sending_step_commands(self):
        batches = []

        class Stub:
            state = snapshot()

            def _request(self, message):
                batches.append(message.decode("ascii").strip().split("\t"))
                self.state = None
                return {"orders": [None if cmd.startswith("move ") else "unavailable"
                                   for cmd in batches[-1][1:]]}

        stub = Stub()
        self.f.encode(stub.state, validate=lambda actions: Battle.validate(stub, actions))
        self.assertEqual(stub.state["frame"], 64)
        self.assertEqual(len(batches), 1)
        for batch in batches:
            self.assertEqual(batch[0], "validate")
            self.assertLessEqual(len(batch[1:]), 512)
        offered = [cmd for batch in batches for cmd in batch[1:]]
        self.assertEqual(len(set(offered)), len(offered))
        self.assertEqual([encode(cmd) for cmd in self.f.candidates if cmd],
                         [cmd for cmd in offered if cmd.startswith("move ")])
        batches.clear()
        orders = [("attack_move", 2**31 - 1, 2**31 - 1, i) for i in range(1051)]
        self.assertEqual(Battle.validate(stub, orders), [False] * len(orders))
        self.assertEqual([len(b) - 1 for b in batches], [512, 512, 27])
        self.assertTrue(all(len("\t".join(batch)) < 32768 for batch in batches))
        self.assertEqual(encode(("deploy", 1)), "deploy 1")
        for bad in (True, 1.0, [], {}, np.int32(1)):
            with self.assertRaises(ValueError):
                encode(("deploy", bad))

    def test_contacts_cannot_survive_fog_or_use_private_labels(self):
        state = snapshot()
        before = self.f.encode(state)
        self.assertEqual(before["map"][MAP.index("fog"), 30, 28], 1)
        self.assertEqual(before["map"][MAP.index("unexplored"), 30, 29], 1)
        self.assertEqual(before["map"][MAP.index("ore_types"), 16, 16], 2)
        state["world"] = {"money": [10000, 50000], "objects": [{"id": -5, "hp": 10}]}
        state["obs"]["contacts"][0]["hp"] = 8
        state["survey"]["runs"].append([30, 25, 32, "water"])
        state["survey"]["ore"].append([28, 30, 7, 1])
        after = self.f.encode(state)
        for key in after:
            np.testing.assert_array_equal(before[key], after[key])
        state["obs"]["contacts"].clear()
        missing = self.f.encode(state)
        self.assertFalse(missing["contacts"].any())
        self.assertFalse(missing["own"][:, OWN.index("target_slot")].any())
        self.assertFalse(any(o and o[0] in ("attack", "disguise", "capture", "infiltrate")
                             for o in self.f.candidates))
        self.assertNotIn(("harvest", 10, 28, 30), self.f.candidates)

    def test_oversampled_map_marks_only_actual_cell_coordinates(self):
        f = BattleFeatures(map_size=512)
        f.reset(MATCH, ARSENAL)
        state = snapshot()
        axis = [v * f.map_size // f.extent for v in range(10, 23)]
        expected = np.zeros((512, 512), dtype=np.uint8)
        expected[np.ix_(axis, axis)] = 1
        for vision in (True, False):
            if not vision:
                del state["survey"]["sight"]
            grid = f.encode(state)["map"]
            for channel in ("land", "visible"):
                np.testing.assert_array_equal(grid[MAP.index(channel)], expected)
            for channel in ("unexplored", "fog"):
                self.assertEqual(grid[MAP.index(channel)].sum(), 4 if vision else 0)

    def test_rejected_placements_do_not_hide_cancel_in_a_small_menu(self):
        state = snapshot()
        state["obs"]["own"] = [unit(15, "POWER", controllable=False)]
        state["production"]["available"] = []
        for size in (2, 8):
            f = BattleFeatures(max_actions=size)
            f.reset(MATCH, ARSENAL)
            obs = f.encode(state, validate=lambda orders: [o == ("cancel_ready",) for o in orders])
            self.assertEqual(f.decode(1), [("cancel_ready",)])
            self.assertEqual(f.decode(0), [])
            self.assertEqual(obs["stats"][STATS.index("actions_truncated")], 0)

    def test_probe_work_stops_at_capacity_and_bounds_rejections(self):
        f = BattleFeatures(max_actions=8)
        f.reset(MATCH, ARSENAL)
        batches = []

        def probe(orders):
            batches.append(len(orders))
            return [allow] * len(orders)

        for allow, count in ((True, 7), (False, 64)):
            batches.clear()
            obs = f.encode(snapshot(), validate=probe)
            self.assertEqual(obs["stats"][STATS.index("actions_truncated")], 1)
            self.assertEqual(sum(batches), count)
            self.assertEqual(f.action_masks().sum(), 8 if allow else 1)

    def test_miner_order_is_distance_then_x_then_y_on_both_sides_of_fast_path(self):
        cells = [(x, y) for x in range(425, 409, -1) for y in range(16, 0, -1)]
        miners = [unit(3, "HARV", x=1, y=1, capacity=30, can_move=False),
                  unit(4, "HARV", x=418, y=8, capacity=30, can_move=False)]
        for count, total in ((1, 256), (2, 255), (2, 256)):
            f = BattleFeatures(max_actions=1024)
            f.reset(dict(MATCH, size=[256, 256]), ARSENAL)
            state = dict(frame=10, obs=dict(own=miners[:count], contacts=[]),
                         survey=dict(sight=[[y, 410, 425, 2] for y in range(1, 17)],
                                     ore=[[x, y, 10, 0] for x, y in cells[:total]]))
            f.encode(state)
            for miner in miners[:count]:
                orders = [o for o in f.candidates if o and o[:2] == ("harvest", miner["id"])]
                x, y = miner["x"], miner["y"]
                expected = sorted(cells[:total], key=lambda p: ((p[0]-x)**2 + (p[1]-y)**2, p))
                self.assertEqual([o[2:] for o in orders], expected)
                for order in orders:
                    encode(order)  # The actual SDK rejects numpy scalar coordinates.

    def test_slots_survive_reordering_and_loss_of_another_unit(self):
        state = snapshot()
        first = self.f.encode(state)
        command = ("attack", 90, 94)
        index = self.f.candidates.index(command)
        state["obs"]["own"].pop(0)
        state["obs"]["own"].reverse()
        state["obs"]["contacts"].pop(0)
        second = self.f.encode(state)
        self.assertEqual(self.f.decode(index), [command])
        np.testing.assert_array_equal(first["candidates"][index], second["candidates"][index])
        self.assertFalse(second["own"][0].any())
        self.assertFalse(second["contacts"][0].any())
        state["obs"]["own"].append(unit(113, "IFV"))
        self.assertEqual(self.f.encode(state)["own"][0, OWN.index("id")], 113)
        self.assertEqual(first["own"][0, OWN.index("id")], 4)

    def test_small_budget_omits_dropped_objects_and_reports_truncation(self):
        f = BattleFeatures(max_own=2, max_contacts=1, max_actions=6, map_size=1)
        f.reset(MATCH, ARSENAL)
        state = snapshot()
        state["obs"]["own"].append(unit(1, "POWER", controllable=False))
        obs = f.encode(state)
        self.assertTrue(f.observation_space.contains(obs))
        stats = dict(zip(STATS, obs["stats"], strict=True))
        self.assertEqual((stats["own_dropped"], stats["contacts_dropped"], stats["actions_truncated"]),
                         (5, 1, 1))
        self.assertEqual(obs["map"][MAP.index("ore_amount"), 0, 0], 12)
        self.assertEqual(obs["map"][MAP.index("ore_types"), 0, 0], 3)
        self.assertEqual(set(obs["own"][:, OWN.index("id")]), {4, 7})
        self.assertNotIn(("capture", 7, 94), f.candidates)
        self.assertNotIn(("enter", 7, 20), f.candidates)
        self.assertEqual(len(f.candidates), 6)

    def test_lock_end_and_reset_invalidate_all_actions(self):
        for key in ("input_locked", "queue_full"):
            state = snapshot()
            self.f.encode(state)
            state["obs"][key] = True
            obs = self.f.encode(state, validate=lambda _: self.fail("must not probe locked orders"))
            self.assertEqual(int(obs["action_mask"].sum()), 1)
        for terminal in ("victory", "defeat", "draw"):
            self.f.encode(snapshot())
            end = self.f.encode(dict(result=terminal, report={"secret": 99}))
            self.assertTrue(self.f.observation_space.contains(end))
            self.assertFalse(end["contacts"].any() or end["own"].any() or end["map"].any())
            self.assertEqual(self.f.action_masks().sum(), 1)
        self.f.encode(snapshot())
        self.f.reset(MATCH, ARSENAL)
        self.assertEqual(self.f.action_masks().sum(), 1)

    def test_public_type_vocabulary_and_legacy_survey(self):
        state = snapshot()
        del state["survey"]["sight"]
        first = self.f.encode(state)
        self.assertNotIn(("move", 4, 30, 30), self.f.candidates)
        self.assertIn(("move", 4, 22, 16), self.f.candidates)
        self.f.reset(MATCH, dict(reversed(list(ARSENAL.items()))))
        for key, data in self.f.encode(state).items():
            np.testing.assert_array_equal(data, first[key])
        f = BattleFeatures(vocabulary=["EXTRA", *ARSENAL])
        f.reset(MATCH, ARSENAL)
        ids = f.type_names
        f.reset(MATCH, {**ARSENAL, "EXTRA": {}})
        self.assertEqual(f.type_names, ids)
        with self.assertRaises(ValueError):
            f.reset(MATCH, {**ARSENAL, "UNKNOWN": {}})
        with self.assertRaises(RuntimeError):
            f.encode(state)
        for options in ({"vocabulary": ["A", "A"]}, {"max_actions": 1}, {"map_size": 0}, {"max_own": True}):
            with self.subTest(opts=options), self.assertRaises(ValueError):
                BattleFeatures(**options)


if __name__ == "__main__":
    unittest.main()
