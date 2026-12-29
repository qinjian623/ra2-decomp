# SPDX-License-Identifier: GPL-3.0-or-later
"""Keep each factory busy when useful and budget for the next attack."""
from collections import Counter
from typing import NamedTuple


class Army(NamedTuple):
    yard: str
    power: str
    barracks: str
    refinery: str
    factory: str
    radar: str
    lab: str
    miner: str
    tank: str
    rifle: str
    aa: str
    artillery: str
    dock: str
    escort: str
    flagship: str


SOVIET = Army("NACNST", "NAPOWR", "NAHAND", "NAREFN", "NAWEAP", "NARADR", "NATECH",
              "HARV", "HTNK", "E2", "HTK", "V3", "NAYARD", "HYD", "DRED")
ALLIED = Army("GACNST", "GAPOWR", "GAPILE", "GAREFN", "GAWEAP", "GAAIRC", "GATECH",
              "CMIN", "MTNK", "E1", "FV", "SREF", "GAYARD", "DEST", "CARRIER")
YURI = Army("YACNST", "YAPOWR", "YABRCK", "YAREFN", "YAWEAP", "NAPSIS", "YATECH",
            "SMIN", "LTNK", "INIT", "YTNK", "TELE", "YAYARD", "BSUB", "BSUB")
SIDES = {"Nod": SOVIET, "GDI": ALLIED, "ThirdSide": YURI}
HEROES = {SOVIET: "BORIS", ALLIED: "TANY", YURI: "YURIPR"}


def construction(army, counts, available, siege, dock, strategy):
    have = counts.copy()
    if army == YURI:
        have[army.refinery] += counts["SMIN"]
    radar = "AMRADR" if "AMRADR" in available or counts["AMRADR"] else army.radar
    plan = [army.power, army.barracks, army.refinery]
    if army == YURI:
        plan += [radar, army.refinery, army.factory, army.power]
    elif strategy == "combined" and army == ALLIED:
        plan += [radar, army.refinery, army.power, army.factory]
    elif strategy == "combined":
        plan += [army.factory, radar, army.power, army.refinery]
    elif strategy == "covert":
        plan += [army.factory, radar, army.power, army.lab, army.refinery]
    else:
        plan += [army.factory, army.refinery, army.power]
        if siege:
            plan.append(radar)
    if dock:
        plan.insert(3 if strategy == "combined" else 5, army.dock)
    if siege and (army == ALLIED or strategy in ("combined", "covert") or dock or counts[army.dock]):
        if army.lab not in plan:
            plan.append(army.lab)
        plan.append(army.power)
    if siege and army != YURI:
        plan.append(army.factory)
    for name in plan:
        if not have[name]:
            if name in available:
                return name
            break
        have[name] -= 1


def build(army, obs, production, siege, rules, *, recruit=False, strategy="auto", sites=(),
          need_transport=False, want_spy=False, save_for_hero=False):
    contacts = obs["contacts"]
    air = sum(e["airborne"] for e in contacts)
    infantry = sum(e["kind"] == "infantry" and not e["airborne"] for e in contacts)
    heavy = sum(e["kind"] == "vehicle" and rules.get(e["name"], {}).get("armor") == 5 for e in contacts)
    counts = Counter(obj["name"] for obj in obs["own"])
    available, busy = production["available"], production["busy"]
    cash = obs.get("money", 0)
    combined = strategy == "combined"
    covert = strategy == "covert"
    spy_tech = covert and army == ALLIED and not counts[army.lab]
    dock = army.dock in sites and army.dock in available and not covert
    if not counts[army.yard]:
        truck = next((o for o in obs["own"] if o["kind"] == "mcv"), None)
        if truck and truck["mission"] == 5 and truck["controllable"] and truck["can_deploy"]:
            yield ("deploy", truck["id"])
    if production["ready"]:
        yield ("place",)
    elif not busy["building"]:
        name = construction(army, counts, available, siege, dock, strategy)
        if name:
            yield ("produce", name)

    # Naval, aircraft, infantry and vehicle lines are independent. Avoid
    # spending the initial refinery budget on expensive support all at once.
    if not busy.get("naval") and counts[army.dock]:
        if (not counts[army.escort] and army.escort in available and
                (not combined or army != ALLIED or counts[army.refinery] >= 2 or cash >= 1700)):
            yield ("produce", army.escort)
        elif army.flagship in available and counts[army.flagship] < 1 and cash >= 900:
            yield ("produce", army.flagship)
        elif air and "AEGIS" in available and not counts["AEGIS"] and cash >= 700:
            yield ("produce", "AEGIS")
        elif cash > 1600 and not combined and counts[army.escort] < 2 and army.escort in available:
            yield ("produce", army.escort)
    if army == ALLIED and not busy.get("aircraft") and not covert:
        jet = "BEAG" if "BEAG" in available else "ORCA"
        price = (2100 if counts[jet] else 450) if combined else 1250
        if jet in available and counts[jet] < (3 if combined else 2) and cash >= price:
            yield ("produce", jet)
    if (not busy.get("defense") and "GTGCAN" in available and not counts["GTGCAN"] and cash > 2000
            and obs["power"] - obs["drain"] >= 100 and (heavy or infantry > 4)):
        yield ("produce", "GTGCAN")

    if not busy["unit"] and army.tank in available:
        escorts = 2 if air else int(counts[army.tank] >= 3 or infantry >= 6)
        miners = counts[army.miner] + (counts[army.refinery] if army == YURI else 0)
        if not miners and army.miner in available:
            yield ("produce", army.miner)
        elif need_transport and army.aa in available and not counts[army.aa]:
            yield ("produce", army.aa)
        elif save_for_hero or spy_tech or (covert and want_spy and not counts["SPY"] and "SPY" in available):
            pass  # Leave enough cash for the lab and the first specialist.
        elif "TNKD" in available and heavy >= 2 and counts["TNKD"] * 2 < heavy and (not air or counts[army.aa]):
            yield ("produce", "TNKD")
        elif army.aa in available and counts[army.aa] < escorts:
            yield ("produce", army.aa)
        elif "TTNK" in available and infantry > 5 and not counts["TTNK"] and counts[army.tank] >= 2:
            yield ("produce", "TTNK")
        elif combined and cash >= 800 and army != ALLIED and not counts["ZEP"] and not counts["DISK"]:
            flyer = "ZEP" if army == SOVIET else "DISK"
            if flyer in available:
                yield ("produce", flyer)
            elif counts[army.tank] < 3:
                yield ("produce", army.tank)
        elif siege and counts[army.artillery] < (2 if army == YURI else 4) and army.artillery in available:
            yield ("produce", army.artillery)
        elif not (combined or covert) or cash >= 1000 or counts[army.tank] < 2:
            yield ("produce", army.tank)

    if busy["infantry"] or army.rifle not in available:
        return
    if recruit:
        engineer = next((n for n in available if n.endswith("ENGINEER")), None)
        if engineer:
            yield ("produce", engineer)
            return
    if save_for_hero:
        hero = HEROES[army]
        if hero in available and cash >= rules[hero]["cost"] and not counts[hero]:
            yield ("produce", hero)
        return
    if want_spy and "SPY" in available and not counts["SPY"] and (covert or cash >= 1000):
        yield ("produce", "SPY")
        return
    if spy_tech or combined and not siege:
        return
    if covert and not any(counts[n] for n in ("TANY", "GHOST", "BORIS", "YURIPR", "IVAN")):
        for name in ("TANY", "GHOST", "BORIS", "YURIPR", "IVAN"):
            if name in available and cash >= rules[name]["cost"]:
                yield ("produce", name)
                return
    if army == YURI:
        if "VIRUS" in available and not counts["VIRUS"]:
            yield ("produce", "VIRUS")
        elif "VIRUS" in available and infantry >= 5 and counts["VIRUS"] < 3:
            yield ("produce", "VIRUS")
        elif "YURI" in available and counts["YURI"] < min(5, 2 + heavy):
            yield ("produce", "YURI")
        elif "BRUTE" in available and counts["BRUTE"] < 5 and cash > 1600:
            yield ("produce", "BRUTE")
        return

    def affordable(name):
        return name in available and cash >= rules[name]["cost"]

    if air and affordable("FLAKT") and counts["FLAKT"] < 3:
        yield ("produce", "FLAKT")
    elif infantry and affordable("SNIPE") and counts["SNIPE"] < 2:
        yield ("produce", "SNIPE")
    elif infantry >= 3 and affordable("DESO") and counts["DESO"] < 2:
        yield ("produce", "DESO")
    elif cash > (5200 if combined or covert else 1800):
        if "GGI" in available and counts["GGI"] < 3:
            yield ("produce", "GGI")
        elif counts[army.rifle] < (20 if army == SOVIET else 11):
            yield ("produce", army.rifle)
