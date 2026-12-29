# SPDX-License-Identifier: GPL-3.0-or-later
"""用简化的公开规则和可见观察测试 Volley.decide，无需游戏素材。"""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from linux.ai.skirmish.volley import Volley  # noqa: E402


def gun(damage=15, **change):
    return dict(slot=0, damage=damage, range=6, min_range=0, rof=24, burst=1, verses=[1, 1],
                ag=True, aa=False, psychic_damage=False, never_use=False, mind_control=False) | change


def fighter(uid, **change):
    return dict(id=uid, name="Rifle", kind="infantry", x=0, y=0, hp=100, armed=True, controllable=True,
                mission=5, deployed=False, can_deploy=False, elite=False, controlled=0, ammo=-1,
                target=None, targets=[[8, 0], [9, 0]], burst_index=0, last_shot=-1, reload=0) | change


def enemy(uid, **change):
    return dict(id=uid, name="Light", x=4, y=0, health="green", airborne=False, kind="infantry") | change


def commander():
    def unit(*weapons, armor=0):
        return dict(armor=armor, hp=100, air_range_bonus=2, weapons=list(weapons), elite_weapons=[])

    arsenal = dict(Rifle=unit(gun()), Heavy=unit(gun(60)), Pierce=unit(gun(60, verses=[0, 1])),
                   Double=unit(gun(30, burst=2)), Flak=unit(gun(slot=1, aa=True, ag=False, min_range=2)),
                   E1=unit(gun(), gun(slot=1)), SREF=unit(gun()), Light=unit(), Armor=unit(armor=1))
    arsenal.update(HTNK=unit(gun(60, rof=52)), GACNST=unit())
    return Volley(dict(spawn=[0, 0], other_spawn=[30, 30], player_side="Nod"), arsenal=arsenal)


def state(frame, own, *, enemies=(), orders=()):
    obs = dict(input_locked=False, own=own, contacts=list(enemies))
    production = dict(ready=None, busy=dict(building=None, infantry=None, unit=None), available=[])
    return dict(obs=obs, frame=frame, production=production, orders=orders)


def orders(own, contacts):
    return commander().decide(state(1200, own, enemies=contacts))


class VolleyTests(unittest.TestCase):
    def test_retreat_survives_lost_contact(self):
        bot = commander()
        tank = fighter(1, name="HTNK", kind="vehicle", x=15, hp=35, targets=[[8, 0]])
        troops = [tank, fighter(2, x=17, targets=[])]
        targets = [enemy(8, x=18)]
        first = bot.decide(state(1200, troops, enemies=targets))
        self.assertIn(("attack", 1, 8), first)
        tank.update(target=8, mission=1, last_shot=1210, reload=50)
        back = bot.decide(state(1212, troops, enemies=targets, orders=[None] * len(first)))
        self.assertIn(("move", 1, 0, 0), back)
        # 敌人消失时还剩 24 帧撤退时间，侧翼移动不应提前把坦克叫回去。
        tank.update(target=None, targets=[], mission=2, x=14, reload=38)
        actions = bot.decide(state(1224, troops, orders=[None] * len(back)))
        self.assertFalse([a for a in actions if a[1] == 1 and a != ("move", 1, 0, 0)])
        tank.update(reload=14)
        resumed = bot.decide(state(1248, troops, orders=[None] * len(actions)))
        self.assertIn(("move", 1, 30, 30), resumed)

    def test_tank_keeps_yard_priority(self):
        tank = fighter(1, name="HTNK", kind="vehicle")
        targets = [enemy(8, health="red"), enemy(9, name="GACNST", kind="building", x=5)]
        self.assertEqual(commander().decide(state(1200, [tank], enemies=targets)), [("attack", 1, 9)])

    def test_rejected_attack_does_not_reserve_damage(self):
        bot = commander()
        troops = [fighter(1, name="Heavy"), fighter(2, name="Heavy")]
        targets = [enemy(8, health="red"), enemy(9)]
        first = bot.decide(state(1200, troops[:1], enemies=targets))
        self.assertEqual(first, [("attack", 1, 8)])
        # 上次没有入队。本轮两人都有弹药，应各打一个目标。
        actions = bot.decide(state(1212, troops, enemies=targets, orders=["queue_full"]))
        self.assertCountEqual([a[2] for a in actions if a[0] == "attack"], [8, 9])

    def test_finish_then_switch(self):
        troops = [fighter(i) for i in (1, 2, 3)]
        self.assertEqual(orders(troops, [enemy(8, health="red"), enemy(9)]),
                         [("attack", 1, 8), ("attack", 2, 8), ("attack", 3, 9)])
        self.assertEqual(orders(troops, [enemy(8, health="yellow"), enemy(9)]),
                         [("attack", i, 8) for i in (1, 2, 3)])

    def test_armor_specialist_first(self):
        troops = [fighter(1, name="Heavy"), fighter(2, name="Pierce")]
        enemies = [enemy(8, name="Armor", health="yellow", kind="vehicle"), enemy(9)]
        self.assertEqual(orders(troops, enemies), [("attack", 1, 9), ("attack", 2, 8)])

    def test_range_and_real_slot(self):
        self.assertEqual(orders([fighter(1)], [enemy(8, health="red", x=7), enemy(9)]), [("attack", 1, 9)])
        flak = fighter(1, name="Flak", targets=[[8, 1], [9, 1]])
        self.assertEqual(orders([flak], [enemy(8, x=1, airborne=True), enemy(9, x=8, airborne=True)]),
                         [("attack", 1, 9)])

    def test_reloading_is_not_a_hit(self):
        targets = [enemy(8, health="red"), enemy(9)]
        busy = fighter(1, name="Double", mission=1, target=8, reload=18, last_shot=1198)
        self.assertEqual(orders([busy, fighter(2)], targets), [("attack", 2, 8)])
        busy.update(burst_index=1, reload=3)
        self.assertEqual(orders([busy, fighter(2)], targets), [("attack", 2, 9)])

    def test_deploy_and_siege_still_use_commander(self):
        troops = [fighter(1, name="E1", can_deploy=True), fighter(2, name="SREF", kind="vehicle")]
        enemies = [enemy(8, health="red"), enemy(9, kind="building")]
        self.assertEqual(orders(troops, enemies), [("deploy", 1), ("attack", 2, 9)])

    def test_ready_before_reloading(self):
        troops = [fighter(1, name="Heavy", reload=8), fighter(2, name="Heavy", reload=0)]
        self.assertEqual(orders(troops, [enemy(8, health="red"), enemy(9)]),
                         [("attack", 1, 9), ("attack", 2, 8)])

    def test_active_attack_and_lost_contact(self):
        soldier = fighter(1, mission=1, target=8)
        self.assertEqual(orders([soldier], [enemy(8), enemy(9)]), [])
        soldier.update(target=None, targets=[[9, 0]], last_shot=1198)
        self.assertEqual(orders([soldier], [enemy(9)]), [("attack", 1, 9)])


if __name__ == "__main__":
    unittest.main()
