# SPDX-License-Identifier: GPL-3.0-or-later
"""Share only the gameplay options of a LAN base battle with joining players."""
import os
import subprocess
import sys

import trial_record

SIGHTS = ("clear", "shroud", "fog")
FLAGS = ("air_support", "naval_support", "shields", "defenses", "engineers",
         "redeploy", "build_off_ally", "destroy_all", "crates")
# Return the existing LanNotice results to the parent menu.
MAP, SETTINGS, MISSING, UNAVAILABLE, SEAT, INCOMPLETE = 21, 25, 27, 28, 32, 34
ADDRESSES = 47
# Local replies only. The host has already sent the existing resume flag.
HOST_RESUMING, HOST_NEW_GAME = 51, 52


def enough_peers(humans, env):
    # A blank local address selects automatic loopback adapters. A manual
    # group needs every other human, not just the host or the computer slots.
    if not env.get("RA2_IPX_LOCAL"):
        return True
    if sum(bool(p) for p in env.get("RA2_IPX_PEERS", "").split(",")) >= humans - 1:
        return True
    print("ra2: add all human players to the configured LAN addresses", file=sys.stderr)
    return False


def encode(args):
    """Forty decimal digits, no filenames, addresses, player input or local UI settings."""
    meta = trial_record.rules(args)
    trial_record.check_rules(meta, humans=args.players - args.computers)
    # Keep the five reserved zeros on every existing game. An optional
    # version digit and 12 bits cover all six computer slots on LAN.
    mask = trial_record.ai_level_mask(meta.get("ai_levels"))
    if mask > 0xfff:
        raise ValueError("too many computer slots for LAN settings")
    levels = f"1{mask:04d}" if mask else "00000"
    flags = "".join("1" if getattr(args, name) else "0" for name in FLAGS)
    teams = "".join(map(str, meta.get("teams", ()))).ljust(8, "0")
    starts = "".join(map(str, meta["starts"] or ())).ljust(8, "0")
    # 02 (external tech sites) and 03 (built-in strait) are mutually
    # exclusive. Older clients must reject these layouts, not build a lake.
    version = "03" if meta.get("strait") else "02" if meta.get("tech_sites") else "01"
    return (f"{version}{args.players}{args.computers}{trial_record.CREDITS.index(meta['credits'])}"
            f"{trial_record.DIFFICULTY.index(meta['difficulty'])}{SIGHTS.index(meta['sight'])}"
            f"{meta.get('starting_units', 0):02d}{flags}{teams}{starts}{int(args.resume)}{levels}")


def decode(message):
    if (len(message) != 40 or not message.isascii() or not message.isdecimal() or
            message[:2] not in ("01", "02", "03") or message[34] not in "01"):
        raise ValueError("invalid host settings format")
    players, computers, credit, level, sight = map(int, message[2:7])
    flags = message[9:18]
    if (not 2 <= players <= 8 or computers > players - 2 or credit >= len(trial_record.CREDITS)
            or level >= len(trial_record.DIFFICULTY) or sight >= len(SIGHTS)
            or set(flags) - {"0", "1"} or (not computers and trial_record.DIFFICULTY[level] != "normal")):
        raise ValueError("invalid host settings")
    teams = list(map(int, message[18:26]))
    starts = list(map(int, message[26:34]))
    if any(teams[players:]) or any(starts[players:]):
        raise ValueError("invalid extra seats in host settings")
    meta = dict(kind="airbase" if flags[0] == "1" else "base", credits=trial_record.CREDITS[credit],
                difficulty=trial_record.DIFFICULTY[level], sight=SIGHTS[sight],
                starts=starts[:players] if any(starts) else None, starting_units=int(message[7:9]))
    if players > 2:
        meta["players"] = players
    if any(teams):
        meta["teams"] = teams[:players]
    for name, enabled in zip(FLAGS[1:], flags[1:]):
        if enabled == "1":
            meta[name] = True
    if message.startswith("02"):
        meta["tech_sites"] = True
    elif message.startswith("03"):
        meta["strait"] = True
    if message[35:] != "00000":
        mask = int(message[36:])
        if message[35] != "1" or not 0 < mask < (1 << (2 * computers)):
            raise ValueError("invalid computer difficulty settings")
        meta["ai_levels"] = [trial_record.AI_LEVELS[(mask >> (2 * i)) & 3] for i in range(computers)]
    trial_record.check_rules(meta, humans=players - computers)
    return meta, computers, message[34] == "1"


def validate(args):
    if not args.join or args.serial or args.replay_file or args.load_save or args.list_saves:
        raise ValueError("--use-host-rules requires --join for a UDP base battle")
    if args.resume and args.record_file:
        raise ValueError("--resume cannot be used with --record-file")
    if (args.credits or args.starting_units is not None or args.starts or args.teams or args.side or
            args.computers or args.players != 2 or args.difficulty or getattr(args, "ai_levels", None) or
            args.shroud or args.fog or getattr(args, "tech_sites", False) or getattr(args, "strait", False) or
            any(getattr(args, name) for name in FLAGS)):
        raise ValueError("--use-host-rules replaces the player count, teams, starts and base settings")
    if args.seat == 1:
        raise ValueError("seat 1 belongs to the host")
    if args.port is not None and not 1024 <= args.port <= 65535:
        raise ValueError("--port must be a number from 1024 to 65535")


def _query(args, runner, root, *, claim=False):
    """A zero-seat query reads the public settings without making a seat offer."""
    seat = args.seat or 2
    env = os.environ.copy()
    env.pop("RA2_TRIAL_HOST_RULES", None)
    env.pop("RA2_TRIAL_REQUEST_SEAT", None)
    if claim:
        env["RA2_TRIAL_REQUEST_SEAT"] = str(seat)
    if args.self_test:
        # Exercise a second request for seat two from the third test adapter.
        adapter = 3 if seat == 2 and env.get("RA2_TEST_LAN_END") == "other-seat" else seat
        env.update(RA2_IPX_LOCAL=f"127.82.66.{adapter}", RA2_IPX_PEERS="127.82.66.1")
    try:
        result = subprocess.run([*runner, "--request-rules", str(args.port or 43317)],
                                cwd=root, env=env, stdout=subprocess.PIPE, timeout=10)
    except (OSError, subprocess.TimeoutExpired) as error:
        print(f"ra2: could not request host settings: {error}", file=sys.stderr)
        return UNAVAILABLE, None
    if result.returncode == SEAT:
        print(f"ra2: seat {seat} is in use. Choose a different seat.", file=sys.stderr)
        return SEAT, None
    if result.returncode:
        print("ra2: no host settings received. Check the UDP port and start a base battle.", file=sys.stderr)
        return (MISSING if result.returncode == MISSING else UNAVAILABLE), None
    try:
        line, = [row for row in result.stdout.splitlines() if row.startswith(b"ra2-rules ")]
        return 0, line[len(b"ra2-rules "):].decode("ascii")
    except ValueError as error:
        print(f"ra2: rejected host settings: {error}", file=sys.stderr)
        return SETTINGS, None


def request(args, runner, root):
    """Check the host's rules before opening the guest's map or asking for a seat."""
    validate(args)
    code, reply = _query(args, runner, root)
    if code:
        return code
    seat = args.seat or 2
    try:
        meta, computers, resume = decode(reply)
    except ValueError as error:
        print(f"ra2: rejected host settings: {error}", file=sys.stderr)
        return SETTINGS
    # The guest opts into loading a local file. Receiving a room's public
    # rules alone can never cause the client to open their save.
    if resume and not args.resume:
        print("ra2: host is resuming an F6 save. Add --resume to load your local save.", file=sys.stderr)
        return HOST_RESUMING
    if args.resume and not resume:
        print("ra2: host is starting a new game. Remove --resume to join.", file=sys.stderr)
        return HOST_NEW_GAME
    humans = meta.get("players", 2) - computers
    if humans < seat:
        print(f"ra2: choose a joining seat from 2 to {humans}", file=sys.stderr)
        return SEAT
    if bool(args.battlefield) != bool(meta["starts"]):
        print("ra2: select the same local battlefield as the host", file=sys.stderr)
        return MAP
    if not args.self_test and not enough_peers(humans, os.environ):
        return INCOMPLETE
    sidebar = args.engine_sidebar
    trial_record.restore_rules(args, meta)
    args.engine_sidebar = sidebar
    args.computers = computers
    if not computers:
        args.difficulty = None
    args.host_rules_reply = reply
    return 0


def reserve(args, runner, root):
    """Only group lobbies offer seats, including two humans with computers."""
    if args.players > 2:
        code, reply = _query(args, runner, root, claim=True)
        if code:
            return code
        if reply != args.host_rules_reply:
            print("ra2: host settings changed before joining. Try again.", file=sys.stderr)
            return SETTINGS
    humans = args.players - args.computers
    print(f"ra2: received host settings, {humans} players, {args.computers} computers, seat {args.seat or 2}",
          flush=True)
    return 0
