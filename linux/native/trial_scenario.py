# SPDX-License-Identifier: GPL-3.0-or-later
"""Editable single-player scenarios for the generated temperate field.

Only the engine interprets the triggers. Check the draft against the supplied
tiles and object types before handing the INI file to Read_Scenario.
"""
from configparser import ConfigParser, Error
import re

from mission_test import briefings, to_ini
from mission_movies import MOVIE_FIELDS
from mission_orders import MissionOrders, waypoint
from mission_technology import PRODUCTION_EVENTS, REQUIRES, SITES
from production_mission_test import overlay, production_fixtures
from trial_sidebar import icons

# A unit-loss trigger and a timeout compete. The timer sets a local variable
# first, so authors can also try chained events and inspect them in the replay.
EXAMPLE = """[Basic]
Name=Hold the crossing
NewINIFormat=4
Player=Home
MultiplayerOnly=no
EndOfGame=yes
[Briefing]
English=Destroy the blue scout before time runs out. Select your red scout, then click the blue one to attack. Keep at least one of your buildings intact.
Chinese=在时限内消灭蓝色侦察车。选中红色侦察车，再点击蓝色侦察车发起攻击。失去所有建筑或超时就会失败。
[VariableNames]
10=Alarm,0
[Triggers]
00000001=TeamA,<none>,Defenders,0,1,1,1,0
00000002=TeamA,<none>,Outpost,0,1,1,1,0
00000003=TeamA,<none>,Clock,0,1,1,1,0
00000004=TeamA,<none>,Timeout,0,1,1,1,0
[Tags]
00000011=0,Defenders,00000001
00000012=0,Outpost,00000002
00000013=0,Clock,00000003
00000014=0,Timeout,00000004
[Events]
00000001=1,9,0,1
00000002=1,10,0,0
00000003=1,47,0,90
00000004=1,36,0,10
[Actions]
00000001=2,28,0,12,0,0,0,0,A,1,0,0,0,0,0,0,A
00000002=1,2,0,0,0,0,0,0,A
00000003=1,56,0,10,0,0,0,0,A
00000004=1,2,0,0,0,0,0,0,A
[Units]
0=Home,Probe,256,19,20,128,Guard,None,0,-1,0,-1,1,0,0
1=Away,Probe,176,22,21,0,Guard,None,0,-1,0,-1,1,0,0
"""

KINDS = {
    "Units": {"Probe", "Collector", "Launch", "Ferry"},
    "Infantry": {"Walker", "Fixer"},
    "Aircraft": {"Kite"},
    "Structures": {"Hub", "Post", "Works", "Plant", "Power", "Pad", "Dock", "Watch", *SITES},
}
TAG_COLUMN = {"Units": 7, "Infantry": 8, "Aircraft": 7, "Structures": 6}
TERRAIN = ("Map", "IsoMapPack5", "OverlayPack", "OverlayDataPack")
MAX_SIZE = 256 * 1024


def parse(data):
    ini = ConfigParser(interpolation=None, delimiters=("=",), strict=True)
    ini.optionxform = str
    try:
        text = data.decode("utf-8-sig")
        if any(len(line) > 512 or not line.expandtabs().isprintable() for line in text.splitlines()):
            raise ValueError("expected printable lines of up to 512 characters")
        ini.read_string(text)
    except (Error, UnicodeError) as exc:
        raise ValueError(f"invalid scenario INI: {exc}") from exc
    if ini.defaults() or any("\n" in v for section in ini.values() for v in section.values()):
        raise ValueError("invalid scenario INI: expected one setting per line")
    return ini


def require(ok, context):
    if not ok:
        raise ValueError("unsupported scenario entry: " + context)


def number(text, largest, context):
    require(re.fullmatch(r"[0-9]{1,8}", text) and int(text) <= largest, context)
    return int(text)


def name(text):
    return re.fullmatch(r"[a-zA-Z0-9 _.-]{1,30}", text)


def location(x, y, label):
    # Keep the initial objects and waypoints on the editable part of the field.
    require(26 <= x + y <= 56 and -15 <= x - y <= 15, label)


def check_trigger_calls(ini, calls):
    # Force calls TriggerClass::Spring synchronously, skipping the tag's
    # re-entry check. Keep targets out of the call stack entirely: no
    # nesting, recursion, or deletion of a caller from its callee.
    if not calls:
        return
    callers = set(calls.values())
    require(callers.isdisjoint(calls), "nested trigger deletion or forced activation")
    involved = callers.union(calls)
    # Object and cell attachments can create several instances of the
    # same trigger. Limit both ends to a single, one-shot mission tag.
    for trigger in sorted(involved):
        events = ini["Events"][trigger].split(",")[1::3]
        require(all(int(event) not in (1, 6, 7, 34) for event in events),
                f"trigger {trigger} needs a mission event independent of objects and cells")
    used = set(ini["CellTags"].values())
    for section, column in TAG_COLUMN.items():
        if section in ini:
            for row in ini[section].values():
                parts = row.split(",")
                if len(parts) > column:
                    used.add(parts[column])
    seen = set()
    for tag, row in ini["Tags"].items():
        mode, _, trigger = row.split(",")
        if trigger in involved:
            require(mode == "0" and trigger not in seen and tag not in used,
                    f"trigger {trigger} must have one unattached one-shot tag")
            seen.add(trigger)
    require(seen == involved, "missing trigger tag for deletion or forced activation")


def check_script(ini, point, orders, technology=None, movies=None):
    triggers = ini["Triggers"]
    tags = ini["Tags"]
    for section in ("Triggers", "Tags", "Events", "Actions"):
        items = ini[section]
        require(len(items) <= 120 and all(re.fullmatch(r"[0-9A-F]{8}", i) for i in items), section)
    require(set(triggers) == set(ini["Events"]) == set(ini["Actions"]), "trigger IDs")
    for key, row in triggers.items():
        parts = row.split(",")
        require(len(parts) == 8 and parts[0] in ("TeamA", "TeamB") and parts[1] == "<none>" and
                name(parts[2]) and all(n in ("0", "1") for n in parts[3:]), "Triggers/" + key)
    tagged = set()
    for key, row in tags.items():
        parts = row.split(",")
        require(len(parts) == 3 and parts[0] in ("0", "1", "2") and name(parts[1]) and
                parts[2] in triggers, "Tags/" + key)
        tagged.add(parts[2])
    for key, row in ini["VariableNames"].items():
        parts = row.split(",")
        number(key, 99, "VariableNames")
        require(len(parts) == 2 and name(parts[0]) and parts[1] in ("0", "1"), "VariableNames/" + key)
    for key, tag in ini["CellTags"].items():
        value = number(key, 511511, "CellTags")
        point(value % 1000, value // 1000, "CellTags/" + key)
        require(tag in tags, "CellTags/" + key)
    proximity = set()
    object_tags = {}
    calls = {}
    # These argument types are the numeric records accepted by TEventClass and
    # TActionClass. Reject references to objects outside the supplied rules.
    for section, width, choices in (
            ("Events", 3, {1: 3, 6: 0, 7: 0, 9: 3, 10: 3, 11: 3, 12: 1000000, 13: 86400, 14: 0,
                           27: 49, 28: 49, 34: 99, 36: 99, 37: 99, 47: 86400, 52: 1000000}),
            ("Actions", 8, {1: 3, 2: 3, 3: 3, 6: 3, 14: 3, 16: 0, 17: 99, 18: 99, 23: 0, 24: 0,
                            25: 86400, 26: 86400, 27: 86400, 28: 49, 29: 49, 56: 99, 57: 99,
                            67: 0, 68: 0})):
        for key, row in ini[section].items():
            label = f"{section}/{key}"
            fields = row.split(",")
            count = number(fields[0], 16, label)
            require(count and len(fields) == 1 + count * width, label)
            for i in range(1, len(fields), width):
                kind = number(fields[i], 127, label)
                if section == "Actions" and kind in (11, 80, 103) and orders:
                    orders.resolve(fields, i, ini, label)
                    continue
                if section == "Actions":
                    if kind in (48, 112):
                        require(fields[i + 1] == "0" and fields[i + 3:i + 7] == ["0"] * 4,
                                label + " camera action")
                        # Setup_Trigger_Scroll indexes five speeds directly.
                        number(fields[i + 2], 4 if kind == 48 else 0, label + " camera speed")
                        waypoint(ini, fields[i + 7], label + " camera")
                        continue
                    require(fields[i + 3:i + 8] == ["0", "0", "0", "0", "A"], label)
                    if kind in (19, 20, 21):
                        require(technology is not None, label + " audio action")
                        fields[i + 1:i + 3] = technology.audio_action(kind, fields[i + 1], fields[i + 2], label)
                        continue
                    if kind in (10, 100, 117):
                        target = fields[i + 2]
                        require(fields[i + 1] == "0" and movies and target in movies, label + " movie")
                        fields[i + 2] = str(movies[target])
                        continue
                    if kind in (12, 22, 53, 54):
                        # Code 2 refers to a trigger ID, not its tag ID. Only
                        # tagged triggers have instances for the action to switch.
                        target = fields[i + 2]
                        require(fields[i + 1] == "2" and target in tagged, label + " trigger target")
                        if kind in (12, 22):
                            require(key != target, label + " cannot delete or force itself")
                            require(target not in calls, label + " duplicate trigger target " + target)
                            calls[target] = key
                        continue
                elif kind in PRODUCTION_EVENTS:
                    require(fields[i + 1] == "0" and technology is not None, label + " production target")
                    fields[i + 2] = technology.production_id(kind, fields[i + 2], label)
                    continue
                require(kind in choices and fields[i + 1] == "0", label)
                value = number(fields[i + 2], choices[kind], label)
                if (section == "Events" and kind == 6) or (section == "Actions" and kind == 14):
                    object_tags.setdefault(key, label)
                if section == "Events" and kind == 34:
                    proximity.add(key)
                if (section == "Actions" and kind in (17, 18)) or (section == "Events" and kind == 34):
                    require(ini.has_option("Waypoints", str(value)), label + " waypoint")
                if kind in (36, 37, 56, 57):
                    require(str(value) in ini["VariableNames"], label + " local flag")
            ini[section][key] = ",".join(fields)
    check_trigger_calls(ini, calls)
    return proximity, object_tags


def check_position(kind, x, y, label, field, technology):
    if kind in REQUIRES and (not technology or REQUIRES[kind] not in technology.enabled):
        raise ValueError(f"{label} requires Technology/{REQUIRES[kind]}=yes")
    water = field.water if field else technology.water if technology else {}
    if kind in ("Dock", "Launch"):
        width = 3 if kind == "Dock" else 1
        level = water.get((x, y))
        require(level is not None and all(water.get((x + dx, y + dy)) == level
                                          for dx in range(width) for dy in range(width)),
                f"{label} needs {width}x{width} water at {x},{y}")
    elif kind == "Ferry" and (x, y) in water:
        return
    elif field:
        field.placement(kind, x, y, label)
    elif kind in SITES:
        from mission_field import foundation
        for i, j in foundation(kind, x, y):
            location(i, j, label)
            require((i, j) not in water, f"{label} needs land at {i},{j}")
            # The built-in field's two rows of ore come from overlay().
            require(not (23 <= i <= 25 and 23 <= j <= 24), f"{label} on ore at {i},{j}")
    else:
        location(x, y, label)
        if water:
            from mission_field import SIZES
            width, height = SIZES.get(kind, (1, 1))
            require(all((x + dx, y + dy) not in water for dx in range(width) for dy in range(height)),
                    f"{label} needs land at {x},{y}")


def validate(ini, template, field=None, orders=None, technology=None, movies=None):
    point = field.point if field else location
    for section in ("CellTags", "VariableNames", "Triggers", "Tags", "Events", "Actions"):
        if section not in ini:
            ini.add_section(section)
    for section in ini.sections():
        require(section in template or section in ("Infantry", "Aircraft", "CellTags"), section)
    for section in (*TERRAIN, "Header"):
        if field:
            require(section not in ini, section + " already supplied by Battlefield")
        else:
            require(section in ini and ini[section] == template[section], section)
    for section in ("Houses", "Neutral", "Special"):
        require(section in ini and ini[section] == template[section], section)
    for section in ("Basic", "Home", "Away"):
        require(section in ini, section)
        for k, v in template[section].items():
            if k == "Name":
                require(name(ini[section].get(k, "")), section + "/Name")
            elif k == "Credits":
                number(ini[section].get(k, ""), 5000, section + "/Credits")
            else:
                require(ini[section].get(k) == v, section + "/" + k)
        require(set(ini[section]) == set(template[section]), section)
    for section in ini.sections():
        if section != "Briefing":
            require(all(item.isascii() and value.isascii() for item, value in ini[section].items()), section)
    if "Briefing" in ini:
        # Reserve space for wrapping in the 301 x 265 dialog label. Count a
        # manual line break as one full row and allow either language alone.
        require(bool(ini["Briefing"]), "Briefing")
        for key, value in ini["Briefing"].items():
            text = value.replace("\\n", "\n")
            require(key in ("English", "Chinese") and text.strip() and
                    all(c == "\n" or c.isprintable() for c in text) and
                    sum(40 if c == "\n" else 1 if c.isascii() else 2 for c in text) <= 300,
                    "Briefing/" + key)
    proximity, object_tags = check_script(ini, point, orders, technology, movies)
    if "Waypoints" in ini:
        for k, v in ini["Waypoints"].items():
            number(k, 99, "Waypoints")
            n = number(v, 511511, "Waypoints/" + k)
            point(n % 1000, n // 1000, "Waypoints/" + k)
    home = False
    check_sites = technology and technology.enabled and "Sites" in technology.enabled
    foundations = {}
    for section, allowed in KINDS.items():
        if section not in ini:
            continue
        require(len(ini[section]) <= 128, section)
        for key, row in ini[section].items():
            label = f"{section}/{key}"
            number(key, 999, label)
            parts = row.split(",")
            require(len(parts) == {"Units": 15, "Infantry": 14, "Aircraft": 12, "Structures": 17}[section] and
                    parts[0] in ("Home", "Away", "Neutral") and parts[1] in allowed, label)
            if parts[1] in SITES:
                require(parts[0] == "Neutral", f"{label} {parts[1]} must start as Neutral")
            home |= parts[0] == "Home"
            require(number(parts[2], 256, label) > 0, label)
            x, y = (number(v, 511 if field else 40, label) for v in parts[3:5])
            check_position(parts[1], x, y, label, field, technology)
            if check_sites and section == "Structures" and parts[1] != "Dock":
                # Docks already require water. Only reject overlaps involving a site.
                from mission_field import foundation
                for p in foundation(parts[1], x, y):
                    if p in foundations:
                        require(parts[1] not in SITES and foundations[p] not in SITES,
                                f"{label} overlaps {foundations[p]} at {p[0]},{p[1]}")
                    foundations[p] = parts[1]
            if section == "Infantry":
                number(parts[5], 4, label)
                number(parts[7], 255, label)
            else:
                number(parts[5], 255, label)
            if section != "Structures":
                require(parts[6] in ("Guard", "Area Guard", "Hunt", "Sleep"), label)
            pos = TAG_COLUMN[section]
            require(parts[pos] == "None" or parts[pos] in ini["Tags"], label + " tag")
            # Event 6 is sent to the object under attack. Action 14 transfers
            # objects attached to the current trigger. Cell tags cannot do either.
            if parts[pos] != "None":
                trigger = ini["Tags"][parts[pos]].split(",")[2]
                object_tags.pop(trigger, None)
                if section != "Structures":  # Event 34 needs a moving object.
                    proximity.discard(trigger)
            require(all(v in ("-1", "0", "1", "None") for v in parts[pos+1:]), label)
    if object_tags:
        label = object_tags[min(object_tags)]
        raise ValueError(f"{label} needs a tag on a unit or building")
    if proximity:
        raise ValueError(f"Events/{min(proximity)} needs a tag on a moving unit for event 34")
    require(home, "no Home unit or building")


def template(root):
    production_fixtures(root, engine_sidebar=True)
    icons(root)
    production = (root / "mission.map").read_bytes()
    return EXAMPLE.replace("\n", "\r\n").encode("utf-8") + production[production.index(b"[Structures]"):]


def read_mission(source, example):
    raw = example
    if source:
        if not source.is_file():
            raise ValueError(f"scenario file not found: {source}")
        with source.open("rb") as stream:
            raw = stream.read(MAX_SIZE + 1)
        require(0 < len(raw) <= MAX_SIZE, "scenario file size")
    return parse(raw)


def read_scenario(source, example, fields, scope="MISSION", *, mission=None, missing_intros=None):
    ini = mission if mission is not None else read_mission(source, example)
    field = fields.select(ini, source)
    orders = MissionOrders(ini, scope)
    # Only the short aliases go into the engine INI. The original filenames
    # may include non-ASCII text and are resolved beside this chapter's map.
    movies = {key: ini["Basic"].pop(key) for key in MOVIE_FIELDS if ini.has_option("Basic", key)}
    # Trigger indices are local to one map. RulesClass loads one movie
    # table for the entire campaign, including its intro and outcome clips.
    clips = {}
    if "Movies" in ini:
        for slot, filename in ini["Movies"].items():
            require(re.fullmatch(r"[0-9]", slot), "Movies/" + slot)
            clips[slot] = len(fields.movies.aliases)
            fields.movies.add(source, scope, slot, filename)
        ini.remove_section("Movies")
    validate(ini, parse(example), field, orders, fields.technology, clips)
    for key, name in movies.items():
        ini["Basic"][key] = fields.movies.add(source, scope, key, name, chapter=fields.chapter,
                                              missing_intros=missing_intros)
    orders.attach(ini)
    if field:
        field.attach(ini, tech_sites=fields.tech_sites)
    elif fields.technology.sea_tiles:
        ini["IsoMapPack5"] = dict(parse(fields.technology.sea_tiles)["IsoMapPack5"])
        ini["Map"].update(Size="0,0,24,24", LocalSize="2,2,20,20")
    if fields.mixed and not field:
        # External maps need the sloped ore variants. The template uses
        # the same ore but with a different overlay number.
        ini["OverlayPack"]["1"] = overlay(255, 102).decode("ascii")
    if "Briefing" in ini:
        lines = ini["Briefing"]
        en = (lines.get("English") or lines["Chinese"]).replace("\\n", "\n")
        zh = (lines.get("Chinese") or en).replace("\\n", "\n")
        ini.remove_section("Briefing")
    else:
        en = zh = ini["Basic"]["Name"]
    return ini, en, zh, orders.messages


def encode(ini):
    # Rewrite from parsed key/value pairs, so comments, whitespace and line
    # endings cannot change how the old INI reader sees a checked record.
    content = "".join(f"[{s}]\n" + "".join(f"{k}={v}\n" for k, v in ini[s].items())
                      for s in ini.sections() if ini[s])
    return to_ini(content)


def prepare(root, source=None, output=None, command=None, reference=None, start=1, *,
            replay=False, missing_intros=None):
    example = template(root)
    if output is not None:
        if reference is not None:
            from mission_field import draft
            example = draft(root, command, example, output, reference, start)
        with output.open("xb") as stream:
            stream.write(example)
        return
    from mission_field import Fields
    fields = Fields(root, command, replay=replay)
    ini, en, zh, messages = read_scenario(source, example, fields, missing_intros=missing_intros)
    fields.finish()
    briefings(root, ("MISSION", en, zh), messages=messages)
    (root / "mission.map").write_bytes(encode(ini) + fields.terrain)
    print(f"ra2: scenario {ini['Basic']['Name']}, {len(ini['Triggers'])} triggers", flush=True)
    return fields.technology.runtime_flags
