# SPDX-License-Identifier: GPL-3.0-or-later
"""List and reopen saved offline trials without importing engine data into the menu."""
from datetime import datetime
import json
from pathlib import Path
import re
import sys
from zipfile import BadZipFile

from battlefield_reference import valid_map_name as personal_map
import trial_record
import trial_store

# Identifiers are the original archive comments, never paths from a menu or a save.
IDENTIFIER = re.compile(r"([a-z]+)-[0-9a-f]{64}(?::([0-9a-f]{2,144}))?")
ERRORS = (ValueError, OSError, BadZipFile, RuntimeError, EOFError, OverflowError)


def encode(args):
    campaign = trial_record.campaign_type(args) or ""
    # Only remember a local leaf name, not the player's home or installation path.
    source = None if args.example or getattr(args, "river", False) else args.battlefield or args.scenario or args.campaign
    info = {"version": 1, "rules": trial_record.rules(args), "campaign": campaign,
            "source": Path(source).name if source else ""}
    # Restoring from the menu must still find maps kept outside --game-dir.
    if (source and (args.battlefield or args.scenario) and personal_map(info["source"])
            and Path(source).absolute().parent == trial_store.directory().parent / "maps"):
        info["user_map"] = True
    return json.dumps(info, separators=(",", ":"), ensure_ascii=True)


def identify(identifier):
    match = IDENTIFIER.fullmatch(identifier)
    if not match:
        raise ValueError("invalid save ID")
    kind, encoded = match.groups()
    if kind not in (*trial_record.KINDS, "campaign"):
        raise ValueError("unknown save type")
    base = trial_store.directory() / (identifier.split(":")[0] + ".zip")
    name = bytes.fromhex(encoded).decode("utf-8") if encoded else None
    path = trial_store.named_slot(base, name) if name else base
    return kind, name, path


def decode(kind, data, *, humans=1):
    if not data or len(data) > 4096:
        raise ValueError("no saved settings. Use the original game settings to resume")
    info = json.loads(data)
    if (not isinstance(info, dict) or set(info) - {"user_map"} != {"version", "campaign", "source", "rules"}
            or type(info["version"]) is not int or info["version"] != 1):
        raise ValueError("unknown save settings")
    rules, campaign, source = info["rules"], info["campaign"], info["source"]
    trial_record.check_rules(rules, humans=humans)
    if (campaign not in ("", "pair", "sample", "custom") or bool(campaign) != (kind == "campaign")
            or rules["kind"] != ("solo" if campaign else kind)):
        raise ValueError("incorrect save mode")
    external = campaign == "custom" or rules.get("custom") or (rules["starts"] is not None and not rules.get("river"))
    if (not isinstance(source, str) or bool(source) != bool(external) or
            (source and (not source.isprintable() or "/" in source or "\\" in source or
                         any(p in ("", ".", "..") for p in source.split(":"))))):
        raise ValueError("invalid local map name")
    if "user_map" in info and (info["user_map"] is not True or not (rules["starts"] or rules.get("custom"))
                               or not personal_map(source)):
        raise ValueError("invalid user map")
    return info


def inspect(identifier):
    kind, name, path = identify(identifier)
    with trial_store.archive(path) as (_, item, stat):
        return kind, name, path, stat.st_mtime_ns, decode(kind, item.comment)


def list_saves():
    root = trial_store.directory()
    if not root.is_dir():
        return
    entries = []
    for path in root.iterdir():
        if path.suffix == ".zip":
            entries.append(path.stem)
        elif path.suffix == ".slots" and not path.is_symlink() and path.is_dir():
            try:
                entries.extend(path.stem + ":" + item.stem for item in path.glob("*.zip"))
            except OSError:
                continue
    rows = []
    for identifier in entries:
        try:
            kind, name, _, modified, info = inspect(identifier)
            stamp = datetime.fromtimestamp(modified / 1e9).strftime("%Y-%m-%d %H:%M")
        except ERRORS:
            # A legacy or unreadable save should not hide any other entries.
            continue
        example = info["rules"].get("example")
        origin = "/" + example if example else info["source"] or "-"
        if info["rules"].get("river"):
            origin = "/river"
        rows.append((modified, stamp, kind, name or "/F6", origin, identifier))
    for _, *row in sorted(rows, reverse=True):
        sys.stdout.buffer.write(("\t".join(row) + "\n").encode("utf-8"))


def check_options(args, *, network=False):
    if any((args.host, args.join, args.skirmish, args.production, args.naval, args.flight,
            args.example, args.sample_campaign, args.export_campaign, args.export_scenario,
            args.base_battle, args.air_support, args.naval_support, args.redeploy, args.build_off_ally,
            args.destroy_all, args.crates, args.shields, args.defenses, args.engineers,
            getattr(args, "tech_sites", False), args.engine_sidebar, args.shroud,
            args.fog, args.credits, args.starting_units is not None, args.difficulty, args.side,
            args.players != 2, args.teams, getattr(args, "ai_levels", None), (args.port is not None or args.serial) and not network,
            args.seat is not None, args.starts, args.resume, args.record_file, args.replay_file)):
        option = "--load-network-save" if network else "--load-save"
        raise ValueError(f"{option} supplies the mode and all game settings")


def restore(args):
    check_options(args)
    kind, name, _, _, info = inspect(args.load_save)
    trial_record.restore_rules(args, info["rules"])
    source, campaign = info["source"], info["campaign"]
    # A moved file may replace the saved leaf name only for that same
    # type of game. check_map still compares the generated world and rules.
    if args.battlefield is not None and (not args.battlefield or not source or info["rules"]["starts"] is None):
        raise ValueError("this save does not use --battlefield")
    if args.scenario is not None and (not args.scenario or kind != "scenario" or not source):
        raise ValueError("this save does not use an external --scenario")
    if args.campaign is not None and (not args.campaign or campaign != "custom"):
        raise ValueError("this save does not use an external --campaign")
    if info.get("user_map"):
        source = str(trial_store.directory().parent / "maps" / source)
    if campaign == "sample":
        args.sample_campaign = True
    elif campaign:
        args.campaign = args.campaign or source
    elif kind == "scenario":
        args.scenario = args.scenario or source
    elif source:
        args.battlefield = args.battlefield or source
    args.resume = True
    return name


def check_map(identifier, root):
    kind, name, path = identify(identifier)
    base = trial_store.slot(kind, root)
    if (trial_store.named_slot(base, name) if name else base) != path:
        raise ValueError("the save requires the original map and matching rules")
