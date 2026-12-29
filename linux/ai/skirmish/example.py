# SPDX-License-Identifier: GPL-3.0-or-later
"""Give long-range snipers first choice of nearby enemy mind controllers."""
import argparse
import json

from . import Commander, play
from .game import ENGINE
from .tactics import PSYCHICS, distance


class Escort(Commander):
    def combat(self, frame, unit, contacts, rally):
        if unit["name"] in ("SNIPE", "VIRUS"):
            weapons = self.tactics.weapons[unit["name"], unit["elite"]]
            for uid, slot in unit["targets"]:
                enemy = contacts[uid]
                gun = weapons.get(slot)
                if (gun and enemy["kind"] == "infantry" and enemy["name"] in PSYCHICS
                        and not enemy["airborne"] and distance(unit, enemy) <= gun["range"] ** 2):
                    return ("attack", unit["id"], uid)
        return super().combat(frame, unit, contacts, rally)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game-dir", required=True)
    parser.add_argument("--engine", default=ENGINE, required=ENGINE is None)
    parser.add_argument("--seed", type=int, default=12345)
    args = parser.parse_args()
    result = play(args.game_dir, engine=args.engine, policy=Escort, seed=args.seed,
                  player="British", enemy="YuriCountry")
    print(json.dumps(result, ensure_ascii=False))
