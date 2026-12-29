# SPDX-License-Identifier: GPL-3.0-or-later
"""在 SDK 默认指挥官上，只改地面部队与可见敌军交火时的目标分配。"""
from collections import Counter
from math import hypot

from .commander import Commander
from .tactics import RAIDERS


# 每轮用可见血条重新估算剩余血量。上轮发射的炮弹不一定命中。
HEALTH = {"green": 1.0, "yellow": .50, "red": .25}
SPECIAL = ("spawner", "temporal", "mind_control", "parasite", "suicide")


class Volley(Commander):
    def decide(self, state):
        frame = state["frame"]
        self.window = max(1, min(12, frame - getattr(self, "frame", frame - 12)))
        self.frame = frame
        self.squad = state["obs"].get("own", ())
        self.plan = None
        return super().decide(state)

    def shots(self, unit, contacts):
        """只计算本轮射程内的直射武器。格子距离无法判断高差和转向耗时。"""
        rules = self.tactics.rules
        guns = self.tactics.weapons.get((unit["name"], unit["elite"]), {})
        for target, slot in unit["targets"]:
            enemy = contacts.get(target)
            gun = guns.get(slot)
            if not enemy or not gun or enemy["kind"] == "building" or any(gun.get(k) for k in SPECIAL):
                continue
            armor = rules.get(enemy["name"], {}).get("armor", -1)
            if not 0 <= armor < len(gun["verses"]):
                continue
            d = hypot(unit["x"] - enemy["x"], unit["y"] - enemy["y"])
            reach = gun["range"] + (rules[unit["name"]]["air_range_bonus"] if enemy["airborne"] else 0)
            if not gun["min_range"] <= d <= reach:
                continue
            score = self.tactics.score(unit, enemy, gun, d)
            if score <= 0:
                continue
            # 连发的默认间隔为 3 至 5 帧，个别武器会更慢。只预留这轮可能打出的部分。
            rounds = min(max(1, gun["burst"] - unit["burst_index"]), 1 + (self.window - 1 - unit["reload"]) // 5)
            if unit["ammo"] > 0:
                rounds = min(rounds, unit["ammo"])
            yield target, (score, gun["damage"] * gun["verses"][armor] * rounds)

    def allocate(self, frame, contacts):
        plan, promised, ready = {}, Counter(), []
        if not contacts:
            return plan
        # 由原指挥官处理防空压制、间谍掩护、部署和特殊任务。
        priority = self.support.threats | self.support.strikes | self.operations.screen
        buildings = {i for i, e in contacts.items() if e["kind"] == "building"}
        for u in self.squad:
            uid, current = u["id"], u.get("target")
            if (not u["armed"] or not u["controllable"] or u["kind"] not in ("infantry", "vehicle")
                    or "captures" in u or "disguises" in u or u["controlled"] or self.support.handles(u)
                    or u["name"] in RAIDERS
                    or "load" in u or self.tactics.rules.get(u["name"], {}).get("naval")
                    or uid == self.operations.car or self.maneuvers.retreating.get(uid, 0) > frame
                    or priority and any(i in priority for i, _ in u["targets"])):
                continue
            recent = 0 <= u["last_shot"] and frame - u["last_shot"] <= self.window
            hold = current in contacts and (u["burst_index"] or recent or u["reload"] >= self.window)
            if hold:
                plan[uid] = None
            if u["ammo"] == 0 or u["reload"] >= self.window:
                continue
            if not hold and u["can_deploy"] and self.tactics.deploy(u, contacts.values()):
                continue
            choices = dict(self.shots(u, contacts))
            if hold:
                if current in choices:
                    promised[current] += choices[current][1]
            elif choices:
                if buildings and any(i in buildings for i, _ in u["targets"]):
                    # 不让近处步兵把攻城火炮或爆破手从建筑上引开。
                    preferred = self.primary_target(u, contacts)
                    if preferred and preferred["kind"] == "building":
                        continue
                # 能先开火的排在前面。同一时刻，先安排只有一种合适目标的兵种。
                best = max(score for score, _ in choices.values())
                options = sum(score >= best * .5 for score, _ in choices.values())
                ready.append((u["reload"], options, u, choices))

        hp = {i: self.tactics.rules[e["name"]]["hp"] * HEALTH[e["health"]]
              for i, e in contacts.items() if e["name"] in self.tactics.rules}
        for _, _, u, choices in sorted(ready, key=lambda r: r[:2]):
            def rank(target):
                score, _ = choices[target]
                # 优先补足已分配火力的目标，够打掉它后再转向。
                if promised[target]:
                    score *= 1.5
                if target == u["target"]:
                    score *= 1.25
                return promised[target] < hp[target], score

            target = max(choices, key=rank)
            promised[target] += choices[target][1]
            plan[u["id"]] = target
        return plan

    def combat(self, frame, unit, contacts, rally):
        # 到这里时，SDK 已选好本轮的掩护目标和运输车。
        if self.plan is None:
            self.plan = self.allocate(frame, contacts)
        uid = unit["id"]
        if uid not in self.plan:
            return super().combat(frame, unit, contacts, rally)
        target = self.plan[uid]
        if target is None:
            # 原脚本会过滤重复指令，也会在装填时让受伤的单位后撤。
            old = self.last.get(uid, (None,))[0]
            if (not unit["burst_index"] and unit["mission"] == 1 and old == ("attack", uid, unit["target"])
                    and any(i == unit["target"] for i, _ in unit["targets"])):
                return old
            return None
        if unit["mission"] == 1 and unit["target"] == target:
            return None
        return ("attack", uid, target)
