# SPDX-License-Identifier: GPL-3.0-or-later
"""Turn an ordered list of editable missions into the engine's MAPSELMD campaign."""
from io import StringIO
from pathlib import Path
import re

from battlefield_reference import local_spelling
from mission_test import briefings, to_ini
from trial_scenario import encode, parse, read_mission, read_scenario, template


def export(root, directory):
    return write_example(template(root), directory)


def write_example(raw, directory):
    # Work on the editable UTF-8 version. The engine receives a separate
    # version with the briefing in CSF and the next level in [Basic].
    missions = []
    for index in range(1, 4):
        ini = parse(raw)
        if index == 2:
            ini["Basic"]["Name"] = "Stand guard"
            ini["Briefing"] = {
                "English": "Keep the base intact for 8 game seconds. Stop the incoming scout.",
                "Chinese": "守住基地 8 个游戏秒。拦截来袭的侦察车。",
            }
            ini["Events"]["00000001"] = "1,47,0,8"
            ini["Units"]["1"] = "Away,Probe,208,23,22,0,Hunt,None,0,-1,0,-1,1,0,0"
            ini["Home"]["Credits"] = "80"
        elif index == 3:
            ini["Basic"]["Name"] = "Last patrol"
            ini["Briefing"] = {
                "English": "Destroy the last patrol. You have 45 game seconds.",
                "Chinese": "在 45 个游戏秒内消灭最后一支巡逻队。",
            }
            ini["Events"]["00000003"] = "1,47,0,45"
            ini["Units"]["1"] = "Away,Probe,224,23,20,0,Guard,None,0,-1,0,-1,1,0,0"
            ini["Home"]["Credits"] = "50"
        data = StringIO()
        ini.write(data, space_around_delimiters=False)
        missions.append(data.getvalue())
    # Do not overwrite any user-authored files, even on a repeat export.
    directory.mkdir()
    for index, data in enumerate(missions, 1):
        with (directory / f"{index}.map").open("x", encoding="utf-8") as f:
            f.write(data)
    path = directory / "missions.campaign"
    with path.open("x", encoding="utf-8") as f:
        f.write("[Campaign]\nCarryOverMoney=0.5\nCarryOverCap=2000\n\n[Missions]\n")
        for index in range(1, len(missions) + 1):
            f.write(f"{index}={index}.map\n")
    return path


def read_list(path):
    if not path.is_file():
        raise ValueError(f"campaign file not found: {path}")
    with path.open("rb") as f:
        data = f.read(16385)
    if not 0 < len(data) <= 16384:
        raise ValueError("invalid campaign file size")
    ini = parse(data)
    if "Missions" not in ini or set(ini.sections()) - {"Campaign", "Missions", "Branches"}:
        raise ValueError("expected a [Missions] list and optional [Campaign] or [Branches] settings")
    options = ini["Campaign"] if "Campaign" in ini else {}
    fraction = options.get("CarryOverMoney", "0")
    cap = options.get("CarryOverCap", "0" if fraction == "0" else "500000")
    if (set(options) - {"CarryOverMoney", "CarryOverCap"} or
            not re.fullmatch(r"(?:0(?:\.\d{1,4})?|1(?:\.0{1,4})?)", fraction, re.ASCII) or
            not re.fullmatch(r"[0-9]{1,6}", cap) or int(cap) > 500000):
        raise ValueError("use CarryOverMoney from 0 to 1 and CarryOverCap from 0 to 500000")
    entries = ini["Missions"]
    keys = [str(i + 1) for i in range(len(entries))]
    if not 2 <= len(entries) <= 16 or set(entries) != set(keys):
        raise ValueError("a campaign needs 2 to 16 missions numbered consecutively from 1")
    branches = {}
    if "Branches" in ini:
        # Global flag 1 selects the alternate destination. A route may skip
        # chapters, but cannot repeat one or exceed the campaign length.
        for source, target in ini["Branches"].items():
            if source not in entries or target not in entries or int(target) <= int(source) + 1:
                raise ValueError(f"invalid branch {source}={target}: use mission numbers and skip at least one")
            branches[int(source)] = int(target)
    levels = []
    for key in keys:
        name = entries[key]
        if Path(name).suffix.lower() != ".map" or any(c in name for c in "/\\:") or not name.isprintable():
            raise ValueError(f"mission {key} must name a .map file in the campaign directory")
        try:
            source = local_spelling(path.parent, name)
        except (OSError, ValueError) as exc:
            raise ValueError(f"mission {key}: {exc}") from exc
        if source.is_symlink():
            raise ValueError(f"mission {key} must name a .map file in the campaign directory")
        levels.append(source)
    return levels, fraction, cap, branches


def prepare(root, path, command=None, *, replay=False, missing_intros=None):
    from mission_field import Fields
    example = template(root)
    if path is None:
        path = write_example(example, root / "example")
    levels, fraction, cap, branches = read_list(path)
    missions = []
    for pos, source in enumerate(levels, 1):
        try:
            missions.append(read_mission(source, example))
        except (OSError, ValueError) as exc:
            raise ValueError(f"mission {pos} ({source.name}): {exc}") from exc
    # Preserve the original numbering, files and save compatibility
    # for campaigns that keep using a single map throughout.
    references = {ini.get("Battlefield", "File", fallback="") for ini in missions}
    fields = Fields(root, command, mixed=len(references) > 1, replay=replay)
    # Only fixed ASCII aliases enter the engine's small filename fields.
    names = ["MISSION"] + [f"PART{i:02d}" for i in range(2, len(levels) + 1)]
    texts, labels = [], {}
    index = ["[SideA]"] + [f"{i}={name}" for i, name in enumerate(names, 1)]
    for pos, (name, source) in enumerate(zip(names, levels), 1):
        try:
            ini, en, zh, messages = read_scenario(source, example, fields, name, mission=missions[pos-1],
                                                  missing_intros=missing_intros)
            labels.update(messages)
        except (OSError, ValueError) as exc:
            raise ValueError(f"mission {pos} ({source.name}): {exc}") from exc
        texts.append((name, en, zh))
        index.extend((f"[{name}]", f"Scenario={name}.MAP"))
        basic = ini["Basic"]
        if pos > 1:
            basic["CarryOverMoney"] = fraction
            basic["CarryOverCap"] = cap
        if pos < len(levels):
            basic["EndOfGame"] = "no"
            basic["NextScenario"] = names[pos] + ".MAP"
            basic["SkipMapSelect"] = "yes"
            index.append("0=" + names[pos])
            if pos in branches:
                alternate = names[branches[pos] - 1]
                basic["AltNextScenario"] = alternate + ".MAP"
                index.append("1=" + alternate)
        (root / f"{name.lower()}.map").write_bytes(encode(ini) + fields.terrain)
    fields.finish()
    (root / "mapselmd.ini").write_bytes(to_ini("\n".join(index) + "\n"))
    briefings(root, *texts, messages=labels)
    print(f"ra2: custom campaign with {len(levels)} missions", flush=True)
    return len(levels), fields.technology.runtime_flags
