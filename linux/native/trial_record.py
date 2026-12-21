# SPDX-License-Identifier: GPL-3.0-or-later
"""Record the engine order stream, then play it offline with the original trial settings."""
import json
import os
from pathlib import Path
import stat
from zlib import crc32

import map_seed
import trial_store
from file_output import output_file

MAGIC = b"RA2 Linux trial replay 1\n"
# Replay and save headers can select a shipped mission, never an arbitrary path.
EXAMPLES = ("training", "outpost", "sentry", "harbour", "escort", "relief")
KINDS = ("solo", "skirmish", "production", "flight", "naval", "base", "airbase", "scenario")
CREDITS = (5000, 10000, 15000, 20000, 30000, 50000)
STARTING_UNITS = range(11)
DIFFICULTY = ("easy", "normal", "hard")
AI_LEVELS = ("default", *DIFFICULTY)
RESOLUTIONS = ("800x600", "1024x768", "1152x864", "1280x720", "1280x800", "1280x960",
               "1280x1024", "1366x768", "1440x900", "1600x900", "1600x1200", "1680x1050",
               "1920x1080", "1920x1200", "2560x1440")


def kind(args):
    if args.scenario is not None:
        return "scenario"
    if args.base_battle:
        return "airbase" if args.air_support else "base"
    if args.naval:
        return "naval"
    if args.flight:
        return "flight"
    if args.production:
        return "production"
    return "skirmish" if args.skirmish else "solo"


def ai_level_mask(levels):
    """Pack in computer slot order, starting with the first seat after the humans."""
    return sum(AI_LEVELS.index(value) << (2 * i) for i, value in enumerate(levels or ()))


def rules(args):
    """Settings shared by replay headers and the offline save list."""
    result = {"kind": kind(args), "credits": args.credits or 10000,
              "difficulty": args.difficulty or "normal",
              "sight": "fog" if args.fog else "shroud" if args.shroud else "clear",
              "starts": (args.starts or list(range(1, args.players + 1))) if args.battlefield else None}
    if getattr(args, "formation", None):
        result["formation"] = args.formation
    if getattr(args, "shield_ai", False):
        result["shield_ai"] = True
    if getattr(args, "tech_sites", False):
        result["tech_sites"] = True
    if getattr(args, "river", False):
        result["river"] = True
    if getattr(args, "strait", False):
        result["strait"] = True
    if args.starting_units:
        result["starting_units"] = args.starting_units
    if args.players > 2:
        result["players"] = args.players
    if args.teams:
        result["teams"] = args.teams
    levels = getattr(args, "ai_levels", None)
    if levels and any(value != "default" for value in levels):
        result["ai_levels"] = list(levels)
    if args.example:
        result["example"] = args.example
    elif args.scenario:
        result["custom"] = True
    if args.side == "blue":
        result["side"] = args.side
    for name in ("shields", "defenses", "engineers", "engine_sidebar", "naval_support",
                 "redeploy", "build_off_ally", "destroy_all", "crates"):
        if getattr(args, name):
            result[name] = True
    return result


def valid_teams(teams, players):
    return (isinstance(teams, list) and players in range(3, 9) and len(teams) == players and
            all(type(t) is int and 0 <= t <= 4 for t in teams) and
            any(2 <= teams.count(t) < players for t in range(1, 5)))


def check_formation(meta, humans):
    # Only the offline skirmish dialog can give a country, a colour and a
    # starting point independently. Legacy replays keep their old seat order.
    spec = meta["formation"]
    players = meta.get("players", 2)
    if (humans != 1 or meta["kind"] not in ("base", "airbase") or
            meta.get("naval_support") or meta.get("side") or not isinstance(spec, dict) or
            set(spec) != {"field", "limit", "speed", "seats"} or
            type(spec["field"]) is not int or spec["field"] not in (0, 1) or
            (meta["starts"] is not None and spec["field"] != 0) or
            type(spec["limit"]) is not int or not players <= spec["limit"] <= 8 or
            type(spec["speed"]) is not int or spec["speed"] not in range(7) or
            not isinstance(spec["seats"], list) or len(spec["seats"]) != players or
            not 2500 <= meta["credits"] <= 20000):
        raise ValueError("invalid skirmish settings")
    colors, starts = set(), set()
    for seat in spec["seats"]:
        if not isinstance(seat, list) or len(seat) != 3 or not all(type(n) is int for n in seat):
            raise ValueError("invalid skirmish seat")
        country, color, start = seat
        if (country not in (0, 1) or color not in range(8) or color in colors or
                (start != -2 and (start not in range(spec["limit"]) or start in starts))):
            raise ValueError("invalid skirmish side, color or start")
        colors.add(color)
        starts.add(start)
    if "teams" in meta:
        teams = meta["teams"]
        if (not isinstance(teams, list) or len(teams) != players or
                not all(type(t) is int and 0 <= t <= 4 for t in teams) or
                any(teams.count(t) == players for t in range(1, 5))):
            raise ValueError("invalid skirmish teams")


def check_rules(meta, *, humans=1):
    if (not isinstance(meta, dict) or set(meta) - {"formation", "side", "shields", "shield_ai", "defenses", "engineers", "engine_sidebar", "custom", "example", "players",
            "teams", "ai_levels", "naval_support", "tech_sites", "strait", "river", "redeploy", "build_off_ally", "destroy_all", "crates", "starting_units"} != {
            "kind", "sight", "credits", "difficulty", "starts"}
            or meta["kind"] not in KINDS or meta["sight"] not in ("clear", "fog", "shroud")
            or type(meta["credits"]) is not int or ("formation" not in meta and meta["credits"] not in CREDITS)
            or ("starting_units" in meta and (meta["kind"] not in ("base", "airbase") or
                type(meta["starting_units"]) is not int or meta["starting_units"] not in STARTING_UNITS))
            or meta["difficulty"] not in DIFFICULTY
            or any(key in meta and (meta[key] is not True or meta["kind"] not in ("base", "airbase", "production"))
                   for key in ("shields", "defenses", "engineers"))
            or ("side" in meta and (meta["kind"] not in ("skirmish", "base", "airbase") or meta["side"] not in ("red", "blue")))
            or any(key in meta and (meta[key] is not True or meta["kind"] not in ("base", "airbase"))
                   for key in ("naval_support", "tech_sites", "redeploy", "build_off_ally", "destroy_all", "crates"))
            or ("shield_ai" in meta and (meta["shield_ai"] is not True or "shields" not in meta or
                                          humans != 1 or meta["kind"] not in ("base", "airbase")))
            or ("tech_sites" in meta and ("engineers" not in meta or meta["starts"] is None))
            or ("river" in meta and (meta["river"] is not True or "tech_sites" not in meta or
                                    "players" in meta or "formation" in meta or
                                    meta["starts"] not in ([1, 2], [2, 1])))
            or ("strait" in meta and (meta["strait"] is not True or "naval_support" not in meta or
                                     "players" in meta or meta["starts"] is not None))
            or ("engine_sidebar" in meta and (meta["engine_sidebar"] is not True or
                                             meta["kind"] not in ("production", "base", "airbase", "naval", "flight")))
            or ("players" in meta and (type(meta["players"]) is not int or meta["players"] not in range(3, 9) or
                                      meta["kind"] not in ("base", "airbase")))
            or ("custom" in meta and (meta["custom"] is not True or meta["kind"] != "scenario"))
            or ("example" in meta and (meta["kind"] != "scenario" or "custom" in meta or
                                       meta["example"] not in EXAMPLES))
            or (meta["kind"] == "scenario" and meta["starts"] is not None)
            or (meta["kind"] not in ("base", "airbase") and meta["sight"] != "clear")):
        raise ValueError("invalid replay settings")
    if "formation" in meta:
        check_formation(meta, humans)
    elif "teams" in meta and not valid_teams(meta["teams"], meta.get("players", 2)):
        raise ValueError("invalid replay teams")
    if "ai_levels" in meta:
        levels = meta["ai_levels"]
        if (meta["kind"] not in ("base", "airbase") or type(humans) is not int or humans < 1 or
                not isinstance(levels, list) or not levels or len(levels) != meta.get("players", 2) - humans or
                any(value not in AI_LEVELS for value in levels)):
            raise ValueError("invalid computer difficulty settings")
    starts = meta["starts"]
    # A dialog map can have unoccupied sites or selected starts above the
    # active player count. Keep the full list in the original map order.
    count = meta["formation"]["limit"] if "formation" in meta else meta.get("players", 2)
    if starts is not None and (not isinstance(starts, list) or len(starts) != count or
                               not all(type(n) is int and 1 <= n <= 8 for n in starts) or
                               len(set(starts)) != len(starts)):
        raise ValueError("invalid replay starting positions")


def restore_rules(args, meta):
    args.formation = meta.get("formation")
    args.example = meta.get("example")
    args.skirmish = meta["kind"] == "skirmish"
    args.production = meta["kind"] == "production"
    args.engineers = meta.get("engineers", False)
    args.tech_sites = meta.get("tech_sites", False)
    args.defenses = meta.get("defenses", False)
    args.engine_sidebar = meta.get("engine_sidebar", False)
    args.flight = meta["kind"] == "flight"
    args.naval = meta["kind"] == "naval"
    args.air_support = meta["kind"] == "airbase"
    args.naval_support = meta.get("naval_support", False)
    args.strait = meta.get("strait", False)
    args.river = meta.get("river", False)
    args.redeploy = meta.get("redeploy", False)
    args.build_off_ally = meta.get("build_off_ally", False)
    args.destroy_all = meta.get("destroy_all", False)
    args.crates = meta.get("crates", False)
    args.base_battle = args.air_support or meta["kind"] == "base"
    args.players = meta.get("players", 2)
    args.teams = meta.get("teams")
    args.ai_levels = meta.get("ai_levels")
    args.starts = meta["starts"]
    args.side = meta.get("side")
    args.shields = meta.get("shields", False)
    args.shield_ai = meta.get("shield_ai", False)
    args.fog = meta["sight"] == "fog"
    args.shroud = meta["sight"] == "shroud"
    if args.base_battle:
        args.credits = meta["credits"]
        args.starting_units = meta.get("starting_units", 0)
        args.difficulty = meta["difficulty"]


def campaign_type(args):
    if args.sample_campaign:
        return "sample"
    if args.campaign is None:
        return None
    return "custom" if args.campaign else "pair"


def chapter_path(root, index):
    return root / ("RECORD.BIN" if index == 1 else f"RECORD{index:02}.BIN")


def transfer(source, destination=None, length=None, checksum=0):
    size = 0
    while length is None or size < length:
        block = source.read(1 << 18 if length is None else min(length - size, 1 << 18))
        if not block:
            break
        size += len(block)
        if size > 0x7fffffff:
            raise ValueError("recording exceeds the engine's file size limit")
        if destination is not None:
            destination.write(block)
        checksum = crc32(block, checksum)
    if not size or (length is not None and length != size):
        raise ValueError("empty or incomplete recording")
    return size, checksum


def setup(root, campaign=False):
    # No resource data, external file names, saved positions or user settings.
    names = ["mission.map", "rulesmd.ini", "aimd.ini", "artmd.ini"]
    if campaign:
        names += ["mapselmd.ini", "intercept.map"]
        names += [f"part{i:02}.map" for i in range(2, 17)]
    return {name: crc32((root / name).read_bytes()) for name in names if (root / name).is_file()}


def _generated_name(settings, starts):
    if not starts or type(settings) is not list or len(settings) != 5:
        return None
    try:
        name = map_seed.generated_name(*settings)
    except ValueError:
        return None
    return name if max(starts) <= settings[0] else None


def _personal_map(name):
    try:
        path = trial_store.directory().parent / "maps" / name
        # A colon separates package entries in the battlefield reader.
        if ".." in path.parts or ":" in str(path):
            return None
        for folder in reversed(path.parents):
            if not stat.S_ISDIR(folder.lstat().st_mode):
                return None
        if stat.S_ISREG(path.lstat().st_mode):
            return path
    except OSError:
        pass
    return None


def _generated_settings(source, starts):
    path = Path(source).absolute()
    settings = map_seed.generated_settings(path.name)
    if settings and _generated_name(settings, starts) == path.name and _personal_map(path.name) == path:
        return settings
    return None


def read(source, stream):
    if source.readline(len(MAGIC)) != MAGIC:
        raise ValueError("not a Linux trial replay")
    raw = source.readline(4097)
    if len(raw) > 4096 or not raw.endswith(b"\n"):
        raise ValueError("invalid replay header")
    try:
        meta = json.loads(raw)
    except (ValueError, RecursionError) as error:
        raise ValueError("invalid replay metadata") from error
    if (not isinstance(meta, dict) or not isinstance(meta.get("setup"), dict)
            or type(meta.get("bytes")) is not int or type(meta.get("checksum")) is not int
            or meta.get("resolution", "800x600") not in RESOLUTIONS):
        raise ValueError("invalid replay settings")
    lan = meta.get("lan")
    check_rules({k: v for k, v in meta.items() if k not in
                 ("resolution", "setup", "bytes", "checksum", "campaign", "chapters", "lan", "game_speed",
                  "generated_map")},
                humans=lan.get("humans") if isinstance(lan, dict) else 1)
    if "generated_map" in meta and (
            "river" in meta or not _generated_name(meta["generated_map"], meta["starts"]) or
            not (meta["kind"] in ("base", "airbase", "skirmish") or "lan" in meta)):
        raise ValueError("invalid generated map settings")
    if "game_speed" in meta and ("lan" in meta or type(meta["game_speed"]) is not int or
                                 meta["game_speed"] not in range(7)):
        raise ValueError("invalid replay game speed")
    if "lan" in meta:
        if (meta["kind"] not in ("solo", "base", "airbase") or "campaign" in meta or
                "chapters" in meta or "side" in meta or
                not isinstance(lan, dict) or set(lan) != {"humans", "seat"} or
                type(lan["humans"]) is not int or type(lan["seat"]) is not int or
                not 2 <= lan["humans"] <= meta.get("players", 2) or not 1 <= lan["seat"] <= lan["humans"] or
                (lan["humans"] == meta.get("players", 2) and meta["difficulty"] != "normal")):
            raise ValueError("invalid multiplayer replay seats")
    if "campaign" in meta or "chapters" in meta:
        parts = meta.get("chapters")
        if (meta.get("campaign") not in ("pair", "sample", "custom") or meta["kind"] != "solo" or
                meta["starts"] is not None or not isinstance(parts, list) or not 1 <= len(parts) <= 16 or
                any(type(n) is not int or n <= 0 for n in parts) or sum(parts) != meta["bytes"]):
            raise ValueError("invalid replay chapters")
    if not 0 < meta["bytes"] <= 0x7fffffff or os.fstat(source.fileno()).st_size != source.tell() + meta["bytes"]:
        raise ValueError("invalid replay length")
    checksum = 0
    for i, length in enumerate(meta.get("chapters", [meta["bytes"]]), 1):
        with chapter_path(stream.parent, i).open("xb") as target:
            _, checksum = transfer(source, target, length, checksum)
    if checksum != meta["checksum"]:
        raise ValueError("damaged replay data")
    return meta


def options(parser):
    files = parser.add_mutually_exclusive_group()
    files.add_argument("--record-file", type=Path, metavar="FILE",
                       help="record a new match without overwriting an existing file")
    files.add_argument("--replay-file", type=Path, metavar="FILE",
                       help="play a recorded trial (Space pauses, Esc or F12 leaves)")


class TrialRecording:
    def __init__(self, args, root):
        self.stream = root / "RECORD.BIN"
        self.output = args.record_file
        self.meta = None
        if not self.output and not args.replay_file:
            return
        if args.resume:
            raise ValueError("recording and playback require a new match")
        if args.replay_file and (args.host or args.join or args.port is not None or
                                 args.serial or args.seat is not None or args.computers):
            raise ValueError("playback is offline and takes no network options")
        if self.output:
            if os.path.lexists(self.output):
                raise ValueError(f"recording already exists: {self.output}")
            if not self.output.parent.is_dir():
                raise ValueError(f"recording directory does not exist: {self.output.parent}")
            return
        with args.replay_file.open("rb") as source:
            self.meta = read(source, self.stream)
        meta = self.meta
        campaign = meta.get("campaign")
        requested = campaign_type(args)
        if campaign == "custom" and requested != campaign:
            raise ValueError("replay requires the original --campaign FILE")
        if requested and requested != campaign:
            raise ValueError("recording uses a different campaign or game mode")
        if campaign == "pair":
            args.campaign = ""
        elif campaign == "sample":
            args.sample_campaign = True
        if (any((args.credits, args.starting_units is not None, args.difficulty, args.shroud, args.fog,
                 args.starts, args.side, args.shields, args.defenses, args.engineers, args.engine_sidebar,
                 args.naval_support, getattr(args, "tech_sites", False), args.redeploy, args.build_off_ally,
                 args.destroy_all, args.crates,
                 args.players != 2, args.teams, getattr(args, "ai_levels", None), args.resolution)) or
                ((args.skirmish or args.production or args.flight or args.naval or args.base_battle or
                  args.scenario is not None) and kind(args) != meta["kind"])):
            raise ValueError("the replay supplies the game mode, starting positions and settings")
        if args.example and args.example != meta.get("example"):
            raise ValueError("recording uses a different example mission")
        if bool(args.scenario) != meta.get("custom", False):
            raise ValueError("replay requires the original --scenario FILE" if meta.get("custom") else
                             "recording does not use a custom scenario")
        if meta["kind"] == "scenario" and not args.scenario:
            args.scenario = ""
        if args.battlefield is None and "generated_map" in meta:
            candidate = _personal_map(_generated_name(meta["generated_map"], meta["starts"]))
            if candidate is not None:
                args.battlefield = str(candidate)
        if "river" in meta and args.battlefield is not None:
            raise ValueError("the river replay supplies its own battlefield")
        if bool(args.battlefield or meta.get("river")) != (meta["starts"] is not None):
            raise ValueError("replay requires the original --battlefield" if meta["starts"] else
                             "recording does not use an external battlefield")
        restore_rules(args, meta)
        if "lan" in meta:
            # Rebuild the same view and set of human seats, without storing
            # any addresses, port names or transport-specific settings.
            lan = meta["lan"]
            args.host = lan["seat"] == 1
            args.join = not args.host
            args.seat = lan["seat"] if args.base_battle else None
            args.computers = args.players - lan["humans"]
            if not args.computers:
                args.difficulty = None
        args.resolution = meta.get("resolution", "800x600")

    def prepare(self, env, args, root):
        env.pop("RA2_TRIAL_RECORD", None)
        env.pop("RA2_REPLAY_PARTS", None)
        env.pop("RA2_REPLAY_GAME_SPEED", None)
        env.pop("RA2_TRIAL_DIFFICULTY", None)
        campaign = campaign_type(args)
        # All GAME_NORMAL missions store the scenario difficulty, including
        # the scout, production, flight and naval exercises.
        if not (args.base_battle or args.skirmish or args.host or args.join):
            difficulty = self.meta["difficulty"] if self.meta else args.difficulty
            if difficulty:
                env["RA2_TRIAL_DIFFICULTY"] = str(DIFFICULTY.index(difficulty))
        if self.meta is not None:
            if setup(root, campaign) != self.meta["setup"]:
                hint = ". Select the original map with --battlefield" if "generated_map" in self.meta else ""
                raise ValueError("replay requires the same battlefield and trial rules" + hint)
            if campaign:
                count = len(self.meta["chapters"])
                total = 2 if campaign == "pair" else int(env["RA2_TRIAL_CHAPTERS"])
                if count > total:
                    raise ValueError("too many replay chapters")
                env["RA2_REPLAY_PARTS"] = str(count)
            if "game_speed" in self.meta:
                env["RA2_REPLAY_GAME_SPEED"] = str(self.meta["game_speed"])
            env["RA2_TRIAL_RECORD"] = "play"
        elif self.output:
            self.meta = rules(args)
            if args.battlefield and not self.meta.get("river"):
                settings = _generated_settings(args.battlefield, self.meta["starts"])
                if settings is not None:
                    self.meta["generated_map"] = settings
            if args.host or args.join:
                self.meta["lan"] = {"humans": args.players - args.computers,
                                    "seat": args.seat or (2 if args.join else 1)}
            if campaign:
                self.meta["campaign"] = campaign
            self.meta["setup"] = setup(root, campaign)
            # Tactical coordinates in old recordings assume an 800x600 display.
            if args.resolution and args.resolution != "800x600":
                self.meta["resolution"] = args.resolution
            env["RA2_TRIAL_RECORD"] = "record"

    def publish(self):
        if not self.output:
            return
        if "lan" in self.meta and not self.stream.is_file():
            # The player left the waiting room before the first frame.
            return
        # Each Read_Scenario restarts the engine frame counter. Keep the
        # original streams separate for validation and join them on disk.
        parts, checksum = [], 0
        for i in range(1, 17 if "campaign" in self.meta else 2):
            path = chapter_path(self.stream.parent, i)
            if i > 1 and not path.is_file():
                break
            if not path.stat().st_size:
                break
            with path.open("rb") as source:
                length, checksum = transfer(source, checksum=checksum)
            parts.append(length)
        if not parts:
            print("ra2: no frames recorded")
            return
        if sum(parts) > 0x7fffffff:
            raise ValueError("recording exceeds the engine's file size limit")
        if "lan" not in self.meta:
            speed = self.stream.with_name("RECORD.SPD").read_bytes()
            if len(speed) == 2 and ord("0") <= speed[1] <= ord("2"):
                self.meta["difficulty"] = DIFFICULTY[speed[1] - ord("0")]
                speed = speed[:1]
            if len(speed) != 1 or not ord("0") <= speed[0] <= ord("6"):
                raise ValueError("invalid game speed in recording")
            self.meta["game_speed"] = speed[0] - ord("0")
        self.meta.update(bytes=sum(parts), checksum=checksum)
        if "campaign" in self.meta:
            self.meta["chapters"] = parts
        with output_file(self.output) as dest:
            dest.write(MAGIC)
            dest.write(json.dumps(self.meta, separators=(",", ":"), sort_keys=True).encode("ascii") + b"\n")
            for i, length in enumerate(parts, 1):
                with chapter_path(self.stream.parent, i).open("rb") as source:
                    transfer(source, dest, length)
        print(f"ra2: recording saved to {self.output}")
