#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare an automatic UDP join with a host that sets up the whole game."""
from argparse import Namespace
import os
from pathlib import Path
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
import lan_rules  # noqa: E402
import trial_record  # noqa: E402
import trial_saves  # noqa: E402
from lan_test_port import match_port, wait_for_host  # noqa: E402


def settings():
    args = Namespace(resume=True, scenario=None, example=None, base_battle=True, players=8, computers=4,
                     starts=list(range(8, 0, -1)), teams=[1, 2] * 4, side=None, fog=True, shroud=False,
                     starting_units=10, credits=50000, difficulty="hard", engine_sidebar=True,
                     battlefield="host-only.yrm", **dict.fromkeys(lan_rules.FLAGS, True))
    wire = lan_rules.encode(args)
    assert len(wire) == 40 and wire.isascii() and wire.isdecimal()
    options, computers, resume = lan_rules.decode(wire)
    expected = trial_record.rules(args)
    del expected["engine_sidebar"]
    assert options == expected and computers == 4 and resume
    assert wire.startswith("01") and "tech_sites" not in options
    assert wire.endswith("00000") and "ai_levels" not in options
    assert wire[18:26] == "12121212"
    args.teams = [1, 2, 3, 4] * 2
    four = lan_rules.encode(args)
    assert four == wire[:18] + "12341234" + wire[26:]
    assert lan_rules.decode(four)[0]["teams"] == args.teams
    args.teams = [1, 2] * 4
    args.ai_levels = ["default"] * 4
    assert lan_rules.encode(args) == wire
    args.ai_levels = ["default", "easy", "normal", "hard"]
    mixed = lan_rules.encode(args)
    assert mixed == wire[:35] + "10228"
    options, computers, resume = lan_rules.decode(mixed)
    assert options == dict(expected, ai_levels=args.ai_levels) and computers == 4 and resume
    args.tech_sites = True
    sites = lan_rules.encode(args)
    assert sites == "02" + mixed[2:]
    options, computers, resume = lan_rules.decode(sites)
    assert options == dict(expected, ai_levels=args.ai_levels, tech_sites=True) and computers == 4 and resume
    restored = Namespace()
    trial_record.restore_rules(restored, options)
    assert restored.tech_sites and restored.engineers and restored.starts == args.starts
    args.sample_campaign, args.campaign = False, None
    saved = trial_saves.encode(args)
    assert trial_saves.decode("airbase", saved, humans=4)["rules"] == trial_record.rules(args)
    engineer = 9 + lan_rules.FLAGS.index("engineers")
    for changed in ("03" + sites[2:], sites[:engineer] + "0" + sites[engineer+1:],
                    sites[:26] + "00000000" + sites[34:]):
        try:
            lan_rules.decode(changed)
        except ValueError:
            continue
        raise AssertionError(changed)
    args.tech_sites = False
    assert lan_rules.encode(args) == mixed and "tech_sites" not in trial_saves.encode(args)
    args.computers = 6
    args.ai_levels = ["hard"] * 6
    assert lan_rules.encode(args) == wire[:3] + "6" + wire[4:35] + "14095"
    assert lan_rules.decode(lan_rules.encode(args))[0]["ai_levels"] == args.ai_levels
    args.computers, args.ai_levels = 4, None
    for tail in ("10000", "10256", "14095", "20001"):
        try:
            lan_rules.decode(wire[:35] + tail)
        except ValueError:
            continue
        raise AssertionError(tail)
    # Check each option individually as well as in combination.
    for name in lan_rules.FLAGS:
        setattr(args, name, False)
        meta, _, _ = lan_rules.decode(lan_rules.encode(args))
        restored = Namespace()
        trial_record.restore_rules(restored, meta)
        assert not getattr(restored, name) and all(getattr(restored, key) for key in lan_rules.FLAGS if key != name)
        setattr(args, name, True)
    for i, invalid in ((0, "9"), (2, "1"), (3, "7"), (4, "8"), (5, "4"), (6, "3"),
                       (8, "1"), (9, "2"), (20, "5"), (26, "7"), (34, "9"), (39, "1"), (39, "０"),
                       (39, ""), (40, "0")):
        try:
            lan_rules.decode(wire[:i] + invalid + wire[i+1:])
        except ValueError:
            continue
        raise AssertionError((i, invalid))


def strait_settings():
    args = Namespace(resume=False, scenario=None, example=None, base_battle=True, players=2, computers=0,
                     starts=None, teams=None, side=None, fog=False, shroud=False, starting_units=2,
                     credits=10000, difficulty=None, engine_sidebar=False, battlefield=None,
                     **dict.fromkeys(lan_rules.FLAGS, False))
    args.naval_support = True
    lake = lan_rules.encode(args)
    assert lake.startswith("01") and "strait" not in lan_rules.decode(lake)[0]
    args.strait = True
    wire = lan_rules.encode(args)
    assert len(wire) == 40 and wire == "03" + lake[2:]
    assert lan_rules.decode(wire) == (trial_record.rules(args), 0, False)
    args.resume = args.air_support = True
    rules, computers, resume = lan_rules.decode(lan_rules.encode(args))
    assert rules == trial_record.rules(args) and not computers and resume
    restored = Namespace()
    trial_record.restore_rules(restored, rules)
    assert restored.base_battle and restored.strait and restored.naval_support and restored.air_support
    assert restored.players == 2 and restored.starts is None
    naval = 9 + lan_rules.FLAGS.index("naval_support")
    for bad in ("04" + wire[2:], "033" + wire[3:], "0321" + wire[4:],
                wire[:naval] + "0" + wire[naval+1:], wire[:26] + "12000000" + wire[34:]):
        try:
            lan_rules.decode(bad)
        except ValueError:
            continue
        raise AssertionError(bad)


def preflight(exe, root):
    port = match_port()
    script = Path(__file__).with_name("mission_test.py").resolve()
    run = [sys.executable, script, "--interactive", exe, "--self-test", "--port", port]
    env = dict(os.environ, HOME=str(root), XDG_CONFIG_HOME=str(root), XDG_DATA_HOME=str(root),
               SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               RA2_CONFIG_READONLY="1", RA2_IPX_LOCAL="", RA2_IPX_PEERS="")
    env.pop("RA2_TEST_LAN_END", None)

    def guest(expected, *extra):
        result = subprocess.run([*run, "--join", "--use-host-rules", *extra], env=env,
                                cwd=root, capture_output=True, timeout=15)
        log = result.stdout + result.stderr
        assert result.returncode == expected and b"Sanitizer" not in log and b"runtime error:" not in log, log[-1500:]

    guest(2, "--credits", "15000")
    guest(2, "--seat", "1")
    guest(2, "--ai-levels", "easy")
    guest(2, "--tech-sites")
    guest(2, "--base-battle", "--strait")
    guest(lan_rules.MISSING)
    # The guest must choose the local file and explicitly opt into loading
    # an F6 save. Neither failed request should reserve the guest's seat.
    host_log = root / "host"
    with host_log.open("wb") as output:
        host = subprocess.Popen([*run, "--host", "--base-battle"], env=env, cwd=root,
                                stdout=output, stderr=subprocess.STDOUT, start_new_session=True)
    try:
        wait_for_host(host, host_log)
        # The self-test normally binds one adapter per seat. Deliberately
        # ask for an invalid seat from the configured second adapter.
        cmd = [arg for arg in run if arg != "--self-test"]
        result = subprocess.run([*cmd, "--join", "--use-host-rules", "--seat", "3"],
                                env=dict(env, RA2_IPX_LOCAL="127.82.66.2", RA2_IPX_PEERS="127.82.66.1"),
                                cwd=root, capture_output=True, timeout=15)
        assert result.returncode == lan_rules.SEAT, result.stderr[-1500:]
        guest(lan_rules.MAP, "--battlefield", "different.yrm")
        guest(lan_rules.HOST_NEW_GAME, "--resume")
        guest(lan_rules.MAP, "--battlefield", "different.yrm")
        assert host.poll() is None
    finally:
        if host.poll() is None:
            os.killpg(host.pid, signal.SIGTERM)
        host.wait(timeout=5)
    print("Host settings, timeout, seat validation, map selection and resume choice OK")


def main():
    exe = Path(sys.argv[1]).resolve(strict=True)
    with TemporaryDirectory(prefix="LAN host rules ") as folder:
        root = Path(folder)
        mode = sys.argv[2]
        if mode == "options":
            settings()
            strait_settings()
            preflight(exe, root)
        elif mode == "strait":
            import lan_record_test as record
            import lan_save_test as save
            args = ("--base-battle", "--strait")
            record.match(exe, root / "record", args=args, follow=True)
            save.match(exe, root / "save", args, follow=True)
        elif mode == "record":
            import lan_record_test as record
            record.match(exe, root / "record", args=record.UNITS, follow=True)
        elif mode == "save":
            import lan_save_test as save
            save.match(exe, root / "save", save.UNITS, follow=True)
        elif mode == "group":
            from base_map_test import eight_starts
            from lan_group_test import match
            field = root / "联机 八人.yrm"
            field.write_bytes(eight_starts())
            match(exe, root, 2, field, (8, 6, 4, 2), teams=(4, 4, 3, 3), computers=2,
                  difficulty="easy", follow=True)
        else:
            raise ValueError(mode)


if __name__ == "__main__":
    main()
