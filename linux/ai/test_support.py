# SPDX-License-Identifier: GPL-3.0-or-later
"""Test the air and naval policy without game assets or a running engine."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from linux.ai.skirmish.support import Support  # noqa: E402


def weapon(reach, slot=0, **changes):
    return dict(slot=slot, range=reach, min_range=0, damage=20, aa=False, ag=True, verses=[1, 1]) | changes


def unit(name, **changes):
    return dict(id=1, x=1, y=5, name=name, controllable=True, armed=True, mission=5,
                elite=False, ammo=1, targets=[[8, 0]]) | changes


def enemy(name="GACNST", **changes):
    return dict(id=8, x=22, y=5, name=name, kind="building", airborne=False, health="green") | changes


class SupportTests(unittest.TestCase):
    def setUp(self):
        aa = weapon(7, slot=1, aa=True, ag=False)
        launch = weapon(25, damage=0, spawner=True)
        self.rules = {
            "ORCA": dict(armor=1, weapons=[weapon(6)]),
            "JUMPJET": dict(armor=0, weapons=[weapon(5, aa=True)]),
            "HTNK": dict(weapons=[weapon(6)]),
            "V3": dict(weapons=[weapon(18, min_range=5, spawner=True, damage=0)]),
            "FLAK": dict(weapons=[weapon(4), aa], air_range_bonus=2),
            "CARRIER": dict(naval=True, weapons=[launch]),
            "BSUB": dict(naval=True, weapons=[weapon(7), launch | dict(slot=1, range=20)]),
            "DEST": dict(naval=True, weapons=[weapon(8)]),
            "SUB": dict(naval=True, weapons=[weapon(7)]),
            "AEGIS": dict(naval=True, weapons=[aa | dict(range=12)]),
            "LCRF": dict(naval=True, weapons=[]),
        }
        self.bot = Support(self.rules, {"x": 1, "y": 5}, (30, 5))

    def orders(self, own, contacts, survey=None, frame=0, locked=False):
        state = dict(frame=frame, obs=dict(input_locked=locked, own=own, contacts=contacts))
        return self.bot.orders(state, survey)

    def test_delegate_only_strike_units(self):
        for name in ("ORCA", "BEAG", "ZEP", "DISK", "JUMPJET", "DEST", "CARRIER"):
            self.assertTrue(self.bot.handles(unit(name)))
        for name in ("HORNET", "ASW", "DMISL", "LCRF", "HTNK", "HARV"):
            self.assertFalse(self.bot.handles(unit(name)))

    def test_rearm_and_do_not_restart_attack(self):
        jet = unit("ORCA")
        self.assertEqual(self.orders([jet], [enemy()]), [("attack", 1, 8)])
        self.assertFalse(self.orders([jet], [enemy()], frame=12))
        self.assertFalse(self.orders([jet | dict(mission=1)], [enemy()], frame=132))
        self.assertFalse(self.orders([jet | dict(ammo=0)], [enemy()], frame=144))
        self.assertEqual(self.orders([jet], [enemy()], frame=360), [("attack", 1, 8)])
        self.assertFalse(self.orders([jet], [enemy(id=9)], frame=480))
        self.assertFalse(self.orders([jet], [enemy()], frame=600, locked=True))

    def test_mid_route_defense_calls_only_local_legal_guns(self):
        # AA is on the approach, outside range of both the airfield and the target.
        targets = {8: enemy(x=42), 9: enemy("FLAK", id=9, x=20, y=13)}
        tank = unit("HTNK", x=20, targets=[[9, 0]])
        self.assertFalse(self.orders([unit("ORCA")], list(targets.values())))
        self.assertEqual(self.bot.suppress(tank, targets), 9)
        self.assertIsNone(self.bot.suppress(tank | dict(x=5), targets))
        self.assertIsNone(self.bot.suppress(tank | dict(targets=[]), targets))
        self.assertIsNone(self.bot.suppress(tank | dict(name="V3", y=12), targets))
        self.assertIsNone(self.bot.suppress(tank, {}))
        self.orders([unit("ORCA", ammo=0)], list(targets.values()))
        self.assertIsNone(self.bot.suppress(tank, targets))

    def test_armor_and_overlapping_air_defenses(self):
        jet = unit("ORCA", targets=[[8, 0], [9, 0]])
        enemies = [enemy("FLAK"), enemy("FLAK", id=9, x=23)]
        self.assertFalse(self.orders([jet, jet | dict(id=2)], enemies))
        self.rules["FLAK"]["weapons"][1]["verses"] = [1, 0]
        self.assertEqual(self.orders([jet], enemies), [("attack", 1, 8)])
        self.assertFalse(self.bot.threats)

    def test_scout_avoids_only_current_air_defenses(self):
        scout = unit("JUMPJET", targets=[])
        self.assertFalse(self.orders([scout], [enemy("FLAK", x=13)]))
        self.assertEqual(self.bot.threats, {8})
        self.assertEqual(self.orders([scout], [], frame=12), [("move", 1, 30, 5)])
        self.assertFalse(self.bot.threats)
        # A defender behind the target cannot shoot at our firing position.
        contacts = [enemy(x=12), enemy("FLAK", id=9, x=20)]
        self.assertEqual(self.orders([unit("ORCA", id=3)], contacts), [("attack", 3, 8)])
        self.assertFalse(self.bot.threats)

    def test_no_hidden_or_unreachable_water(self):
        ship = unit("DEST")
        self.assertFalse(self.orders([ship], []))
        chart = dict(runs=[[5, 1, 6, "water"], [5, 7, 9, "bridge"], [5, 10, 30, "water"],
                           [4, 1, 30, "land"], [6, 1, 30, "blocked"]])
        self.assertEqual(self.orders([ship], [], chart), [("move", 1, 6, 5)])
        self.assertFalse(self.orders([ship], [], chart, frame=12))
        chart = dict(runs=[[5, 1, 30, "water"]])
        self.assertEqual(self.orders([ship], [enemy()], chart, frame=180), [("move", 1, 14, 5)])
        self.assertEqual(self.orders([ship | dict(x=14)], [enemy()], chart, frame=192), [("attack", 1, 8)])

    def test_escort_holds_a_coast_but_still_engages_or_scouts_new_water(self):
        self.bot.combined = True
        ship = unit("DEST")
        chart = dict(runs=[[5, 1, 15, "water"]])
        advance = [("move", 1, 15, 5)]
        self.assertEqual(self.orders([ship], [], chart), advance)
        ship["x"] = 14
        for f in (120, 300, 480):
            self.assertEqual(self.orders([ship], [], chart.copy(), frame=f), advance)
        self.assertFalse(self.orders([ship], [], chart.copy(), frame=660))
        self.assertFalse(self.orders([ship], [], chart.copy(), frame=840))
        self.assertEqual(self.orders([ship], [enemy()], chart, frame=852), [("attack", 1, 8)])
        self.assertEqual(self.orders([ship], [], dict(runs=[[5, 1, 20, "water"]]), frame=1044),
                         [("move", 1, 20, 5)])

    def test_rejected_ship_goal_is_not_repeated_after_a_new_survey(self):
        ship = unit("DEST")
        chart = dict(runs=[[5, 1, 6, "water"], [5, 7, 9, "bridge"]])
        sent = self.orders([ship], [], chart)
        self.bot.feedback([("move", 5, 2, 5), *sent], ["cannot_move", "cannot_move"])
        self.assertEqual(self.bot.blocked, {(6, 5)})
        self.assertEqual(self.orders([ship], [], chart.copy(), frame=120), [("move", 1, 5, 5)])
        self.bot.blocked.update((x, 5) for x in range(1, 6))
        self.assertFalse(self.orders([ship], [], chart.copy(), frame=240))

    def test_actual_weapon_slot_and_launcher(self):
        self.assertEqual(self.orders([unit("CARRIER")], [enemy()]), [("attack", 1, 8)])
        self.assertFalse(self.orders([unit("BSUB", id=2)], [enemy(x=7)]))
        self.assertEqual(self.orders([unit("BSUB", id=2, targets=[[8, 1]])], [enemy(x=21)]),
                         [("attack", 2, 8)])
        sub = unit("SUB", id=4)
        self.assertFalse(self.orders([sub], [enemy(x=7)]))
        self.assertEqual(self.orders([sub], [enemy("DEST", x=7)]), [("attack", 4, 8)])
        cruiser = unit("AEGIS", id=3, targets=[[8, 1]])
        self.assertFalse(self.orders([cruiser], [enemy(x=7)]))
        self.assertEqual(self.orders([cruiser], [enemy("ORCA", airborne=True, x=9)]), [("attack", 3, 8)])

    def test_ship_and_tank_cover_a_blocked_aircraft_even_if_ship_is_first(self):
        self.bot.combined = True
        targets = {8: enemy(x=21), 9: enemy("FLAK", id=9, x=14)}
        ship = unit("DEST", id=2, x=16, targets=[[8, 0], [9, 0]])
        tank = unit("HTNK", id=3, x=11, targets=[[9, 0]])
        self.assertEqual(self.orders([ship, unit("ORCA")], list(targets.values())), [("attack", 2, 9)])
        self.assertEqual(self.bot.suppress(tank, targets), 9)
        del targets[9]
        self.assertEqual(self.orders([ship, unit("ORCA")], list(targets.values()), frame=24),
                         [("attack", 1, 8), ("attack", 2, 8)])
        self.assertFalse(self.bot.threats)
        self.assertEqual(self.bot.suppress(tank | dict(x=16, targets=[[8, 0]]), targets), 8)
        self.assertIsNone(self.bot.suppress(tank | dict(targets=[[8, 0]]), targets))
        self.orders([], [], frame=36)
        self.assertFalse(self.bot.strikes)

    def test_elite_slot_and_minimum_range(self):
        self.rules["DEST"]["elite_weapons"] = [weapon(11, min_range=3)]
        ship = unit("DEST", elite=True)
        self.assertFalse(self.orders([ship], [enemy(x=3)]))
        self.assertFalse(self.orders([ship | dict(elite=False)], [enemy(x=11)]))
        self.assertEqual(self.orders([ship], [enemy(x=11)]), [("attack", 1, 8)])


if __name__ == "__main__":
    unittest.main()
