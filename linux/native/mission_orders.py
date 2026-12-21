# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare localized labels and map-local reinforcements for TActionClass."""
import re


def identifier(text, section):
    if not re.fullmatch("[A-Za-z][A-Za-z0-9_]{0,15}", text):
        raise ValueError(f"invalid {section} name: {text}")


def take(ini, section):
    rows = dict(ini[section]) if section in ini else {}
    if len(rows) > 32 or len({key.upper() for key in rows}) != len(rows):
        raise ValueError(f"expected at most 32 distinct names in {section}")
    for key in rows:
        identifier(key, section)
    ini.remove_section(section)
    return rows


def waypoint(ini, letters, context):
    # Waypoint_From_Name accepts A..Z, AA..ZZ. Editable missions use 0..99.
    if not re.fullmatch("[A-Z]{1,2}", letters):
        raise ValueError(f"invalid {context} waypoint: {letters}")
    point = sum((ord(c)-64) * 26**i for i, c in enumerate(reversed(letters))) - 1
    if point > 99 or not ini.has_option("Waypoints", str(point)):
        raise ValueError(f"unknown {context} waypoint: {letters}")
    return point


def route(ini, name, text):
    # ScriptTypeClass reads at most MAX_TEAM_MISSIONS entries. Use the
    # original TeamMissionType numbers and the same attack target as Attack.
    steps = text.split(",")
    if not text or len(steps) > 50:
        raise ValueError(f"expected 1 to 50 steps in route {name}")
    script = []
    for line, step in enumerate(steps, 1):
        command, sep, arg = step.strip().partition(":")
        if command in ("Move", "Patrol"):
            point = waypoint(ini, arg, f"route {name} step {line}")
            script.append((3 if command == "Move" else 16, point))
        elif command == "Guard" and re.fullmatch("[1-9][0-9]{0,4}", arg) and int(arg) <= 86400:
            script.append((5, int(arg)))
        elif command == "Attack" and not sep and line == len(steps):
            script.append((0, 1))
        elif command == "Loop" and line == len(steps) and re.fullmatch("[1-9][0-9]?", arg) and int(arg) < line:
            # TMission_LOOP sets the line to n-2, then Next_Mission advances
            # it once. Do not spin on a single destination with no delay.
            cycle = script[int(arg)-1:]
            points = {ini["Waypoints"][str(n)].lstrip("0") for op, n in cycle if op in (3, 16)}
            if len(points) < 2 and not any(op == 5 for op, _ in cycle):
                raise ValueError(f"route {name} loop needs a guard or two different waypoints")
            script.append((6, int(arg)))
        else:
            raise ValueError(f"invalid route {name} step {line}: {step}")
    return script


class MissionOrders:
    def __init__(self, ini, scope):
        self.labels, self.messages, self.teams = {}, {}, {}
        english, chinese = take(ini, "Messages"), take(ini, "MessagesZH")
        for name in sorted(english.keys() | chinese.keys()):
            en = english.get(name, chinese.get(name))
            zh = chinese.get(name, en)
            if not all(t and t.isprintable() and len(t.encode("utf-16-le")) <= 180 for t in (en, zh)):
                raise ValueError(f"invalid message: {name}")
            key = f"MSG:{scope}:{name}"
            if key.upper() in self.messages:
                raise ValueError(f"duplicate message name: {name}")
            self.labels[name] = key.upper()
            self.messages[key.upper()] = en, zh

        self.routes = {"Guard": [(5, 1)], "Attack": [(0, 1)]}
        for name, text in take(ini, "Routes").items():
            if name.lower() in ("guard", "attack"):
                raise ValueError(f"reserved route name: {name}")
            self.routes[name] = route(ini, name, text)

        for i, (name, row) in enumerate(take(ini, "Reinforcements").items()):
            pieces = row.split(",")
            if (len(pieces) not in (4, 6) or pieces[0] not in ("Home", "Away") or
                    pieces[1] not in self.routes or
                    not all(re.fullmatch("[1-8]", n) for n in pieces[2::2]) or
                    any(t not in ("Probe", "Walker") for t in pieces[3::2]) or
                    len(set(pieces[3::2])) != len(pieces[3::2])):
                raise ValueError(f"invalid reinforcement: {name}")
            country = "TeamA" if pieces[0] == "Home" else "TeamB"
            members = list(zip(pieces[2::2], pieces[3::2]))
            self.teams[name] = f"TR{i:03}", country, pieces[1], members

    def resolve(self, row, index, ini, label):
        action, code, name, *tail = row[index:index+8]
        if tail[:4] != ["0"] * 4:
            raise ValueError(f"unexpected action arguments: {label}")
        if int(action) in (11, 103):
            if code != "4" or name not in self.labels or tail[-1] != "A":
                raise ValueError(f"unknown message or invalid message action: {label}")
            if int(action) == 103 and any(len(t.encode("utf-16-le")) > 60
                                       for t in self.messages[self.labels[name]]):
                raise ValueError(f"timer label too long: {name}")
            row[index+2] = self.labels[name]
        else:
            if code != "1" or name not in self.teams:
                raise ValueError(f"unknown reinforcement: {label}")
            waypoint(ini, tail[-1], "reinforcement")
            row[index+2] = self.teams[name][0] + "T"

    def attach(self, ini):
        if not self.teams:
            return
        for section in ("TeamTypes", "TaskForces", "ScriptTypes"):
            ini.add_section(section)
        for i, (name, (prefix, country, order, members)) in enumerate(self.teams.items()):
            team, force, script = (prefix + suffix for suffix in "TFS")
            ini["TeamTypes"][str(i)] = team
            ini["TaskForces"][str(i)] = force
            ini["ScriptTypes"][str(i)] = script
            ini[team] = dict(Name=name, House=country, VeteranLevel="1", Loadable="no",
                             Full="yes", Autocreate="no", Prebuild="no", Reinforce="no",
                             Recruiter="no", Suicide="no", Aggressive="yes" if order == "Attack" else "no",
                             Priority="5", Max="1", Group="-1", Script=script, TaskForce=force)
            ini[force] = dict(Name=name, Group="-1")
            for j, (count, unit) in enumerate(members):
                ini[force][str(j)] = f"{count},{unit}"
            ini[script] = {"Name": order}
            for j, (command, value) in enumerate(self.routes[order]):
                ini[script][str(j)] = f"{command},{value}"
