# SPDX-License-Identifier: GPL-3.0-or-later
"""Ore orders from ordinary player observations. No game installation required."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from linux.ai.skirmish.mining import Mining  # noqa: E402

HOME = dict(x=4, y=10)


def miner(uid, **changes):
    return dict(id=uid, name="HARV", x=5, y=10, mission=10, load=0, capacity=40, controllable=True) | changes


def snapshot(*extras, frame=180):
    own = [dict(name="NAREFN", **HOME), miner(1, x=7, load=12), *extras]
    survey = dict(ore=[[7, 10, 11, 0], [8, 10, 9, 1], [17, 10, 11, 0], [26, 10, 11, 0]],
                  runs=[[10, 4, 50, "land"]])
    return dict(frame=frame, obs=dict(own=own, contacts=[]), survey=survey)


class MiningTests(unittest.TestCase):
    def test_separate_fields_and_no_repeat(self):
        mining = Mining(HOME)
        state = snapshot(miner(3), miner(2, name="CMIN"))
        self.assertEqual(mining.refinery_target(state), (17, 10))
        self.assertEqual(mining.orders(state), [("harvest", 2, 17, 10), ("harvest", 3, 26, 10)])
        self.assertEqual(mining.orders(state), [])
        self.assertEqual(mining.orders(snapshot(miner(2), frame=360)), [])
        self.assertEqual(mining.orders(snapshot(miner(2, x=17, load=5), frame=540)), [])
        self.assertEqual(mining.orders(snapshot(miner(2), frame=1260)), [])

    def test_leave_active_or_nonstandard_miners_alone(self):
        self.assertEqual(Mining(HOME).orders(snapshot()), [])
        for changes in [dict(name="SMIN"), dict(name="SLAV"), dict(load=1), dict(load=40),
                        dict(capacity=0), dict(controllable=False), dict(x=8),
                        dict(mission=2), dict(mission=7), dict(mission=12), dict(mission=16)]:
            with self.subTest(changes=changes):
                self.assertEqual(Mining(HOME).orders(snapshot(miner(2, **changes))), [])

    def test_miner_already_harvesting_beside_the_selected_deposit(self):
        unit = miner(2, x=16, y=11, name="CMIN")
        state = snapshot(unit)
        state["survey"]["runs"].append([11, 4, 50, "land"])
        self.assertEqual(Mining(HOME).orders(state), [])
        unit["mission"] = 5
        self.assertEqual(Mining(HOME).orders(state), [("harvest", 2, 17, 10)])

    def test_retry_after_unconfirmed_delivery_and_remember_first_patch(self):
        mining = Mining(HOME)
        first = snapshot()
        first["obs"]["own"][1]["x"] = 17
        mining.orders(first)
        for frame, expected in [(360, [("harvest", 2, 7, 10)]), (540, []), (1260, [("harvest", 2, 7, 10)])]:
            state = snapshot(miner(2), frame=frame)
            state["obs"]["own"][1] = miner(1, mission=16)
            self.assertEqual(mining.orders(state), expected)

    def test_bridge_water_and_unknown_cells(self):
        state = snapshot(miner(2))
        runs = state["survey"]["runs"] = [[10, 4, 11, "land"], [10, 13, 50, "land"]]
        for gap in [None, "water", "blocked", "bridge"]:
            with self.subTest(gap=gap):
                runs[2:] = [[10, 12, 12, gap]] if gap else []
                mining = Mining(HOME)
                self.assertEqual(mining.refinery_target(state), (17, 10) if gap == "bridge" else None)
                self.assertEqual(mining.orders(state), [("harvest", 2, 17, 10)] if gap == "bridge" else [])

    def test_only_new_surveys_dispatch_and_new_threats_veto_expansion(self):
        mining = Mining(HOME)
        mining.orders(snapshot())
        state = snapshot(miner(2), frame=192)
        del state["survey"]
        self.assertEqual(mining.orders(state), [])
        self.assertIsNone(mining.refinery_target(state))
        state = snapshot(miner(2), frame=360)
        state["obs"]["contacts"] = [dict(name="HTNK", x=19, y=10)]
        self.assertIsNone(mining.refinery_target(state))
        self.assertEqual(mining.orders(state), [])

    def test_expansion_avoids_a_covered_field_and_long_trips(self):
        mining = Mining(HOME)
        state = snapshot(miner(2))
        state["survey"]["ore"] = [[x, 10, 12, 0] for x in range(7, 19)] + [[45, 10, 12, 1]]
        self.assertIsNone(mining.refinery_target(state))
        state["obs"]["own"].pop(0)
        self.assertEqual(mining.orders(state), [])
        self.assertIsNone(mining.refinery_target(state))


if __name__ == "__main__":
    unittest.main()
