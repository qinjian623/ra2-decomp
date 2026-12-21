# SPDX-License-Identifier: GPL-3.0-or-later
"""Recover local LAN roles and game settings without opening a connection."""
from datetime import datetime
import re
import sys

import trial_record
import trial_saves
import trial_store

IDENTIFIER = re.compile(r"(?:previous-)?(serial-)?p([2-8])-c([0-6])-s([1-8])-(solo|base|airbase)-[0-9a-f]{64}")


def inspect(identifier):
    match = IDENTIFIER.fullmatch(identifier)
    if not match:
        raise ValueError("invalid network save ID")
    serial, total, cpus, seat, kind = match.groups()
    total, cpus, seat = int(total), int(cpus), int(seat)
    humans = total - cpus
    if humans < 2 or seat > humans or (serial and total != 2):
        raise ValueError("invalid network seat")
    path = trial_store.directory() / "network" / (identifier + ".zip")
    if path.parent.is_symlink():
        raise ValueError("expected a regular network save directory")
    with trial_store.archive(path) as (_, item, stat):
        # Only consult the central directory. The engine still validates
        # the world, frame and peer checksums during the original F6 load.
        frame = trial_store.lan_stamp(item.comment.decode("ascii")).split("-")[0]
        extra = item.extra
        if len(extra) < 5 or extra[:2] != b"RA" or int.from_bytes(extra[2:4], "little") != len(extra) - 4:
            raise ValueError("save has no settings. Choose the same options and use --resume")
        info = trial_saves.decode(kind, extra[4:], humans=humans)
    rules = info["rules"]
    if (rules.get("players", 2) != total or "side" in rules or
            (not cpus and rules["difficulty"] != "normal") or
            (kind == "solo" and rules["credits"] != 10000)):
        raise ValueError("inconsistent network settings")
    return stat.st_mtime_ns, seat, humans, cpus, frame, "serial" if serial else "udp", info


def list_saves():
    folder = trial_store.directory() / "network"
    if folder.is_symlink() or not folder.is_dir():
        return
    rows = []
    for path in folder.glob("*.zip"):
        try:
            modified, seat, humans, cpus, frame, transport, info = inspect(path.stem)
            stamp = datetime.fromtimestamp(modified / 1e9).strftime("%Y-%m-%d %H:%M")
        except trial_saves.ERRORS:
            # Older manual saves and unreadable entries must not hide newer ones.
            continue
        # A saved external map has a leaf name. Slash-prefixed markers are
        # reserved for built-in maps and must never open a file chooser.
        origin = "/river" if info["rules"].get("river") else info["source"] or "-"
        rows.append((modified, stamp, info["rules"]["kind"], seat, humans, cpus, frame,
                     transport, origin, path.stem))
    for _, *row in sorted(rows, reverse=True):
        sys.stdout.buffer.write(("\t".join(map(str, row)) + "\n").encode("utf-8"))


def restore(args):
    trial_saves.check_options(args, network=True)
    if args.scenario is not None or args.campaign is not None or args.use_host_rules or args.computers:
        raise ValueError("--load-network-save already supplies the map type and settings")
    _, seat, _, cpus, _, transport, info = inspect(args.load_network_save)
    # The archive does not choose an address, port or physical device.
    if (transport == "serial") != bool(args.serial):
        raise ValueError("choose --serial COM1-4 for cable saves and UDP for LAN saves")
    source = info["source"]
    if args.battlefield is not None and (not source or not args.battlefield):
        raise ValueError("this network save does not use --battlefield")
    if info.get("user_map"):
        source = str(trial_store.directory().parent / "maps" / source)
    if source:
        args.battlefield = args.battlefield or source
    trial_record.restore_rules(args, info["rules"])
    args.host, args.join = seat == 1, seat != 1
    args.seat = seat if args.base_battle else None
    args.computers = cpus
    if not cpus:
        args.difficulty = None
    args.resume = True


def check_map(args, root):
    # Refuse a moved map whose terrain or generated settings would direct
    # the original --resume lookup to a different save in the same folder.
    base = trial_store.slot(trial_record.kind(args), root)
    if not args.load_network_save.endswith("-" + base.stem):
        raise ValueError("this network save requires the original map and matching rules")
