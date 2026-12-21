#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise lobby mistakes, cancellation and disconnects on loopback or a private PTY pair."""
import os
from contextlib import nullcontext
from pathlib import Path
import signal
import subprocess
import sys
from tempfile import TemporaryDirectory
import time

sys.dont_write_bytecode = True
from lan_test_port import match_port  # noqa: E402
from base_map_test import eight_starts, plateau  # noqa: E402
from lan_group_map_test import field as group_field  # noqa: E402


def check(exe, root, cable_factory=None):
    script = Path(__file__).resolve().with_name("mission_test.py")
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy",
               SDL_RENDER_DRIVER="software", RA2_CONFIG_READONLY="1",
               RA2_IPX_LOCAL="", RA2_IPX_PEERS="", XDG_CONFIG_HOME=str(root / "config"))

    def play(name, *seats):
        with (cable_factory() if cable_factory else nullcontext()) as cable:
            match(name, seats, cable)

    def match(name, seats, cable):
        children = []
        port = None if cable else match_port()
        deadline = time.monotonic() + 45
        disconnect = name.endswith("disconnect")
        stopped = False
        resumed = False
        try:
            for i, (args, action, expected) in enumerate(seats):
                output = root / str(i)
                opts = ["--serial", cable.ports[i]] if cable else ["--port", port]
                options = cable.environment(env, i) if cable else env
                if cable and action == "missing-com":
                    options.pop("RA2_" + cable.ports[i])
                cmd = [sys.executable, script, "--interactive", exe, "--self-test", *opts,
                       "--language", "en" if i else "zh", *args]
                with output.open("wb") as log:
                    proc = subprocess.Popen(cmd, cwd=root, env=dict(options, RA2_TEST_LAN_END=action),
                                            stdout=log, stderr=subprocess.STDOUT, start_new_session=True)
                children.append((proc, output, expected))
            while any(child.poll() is None for child, *_ in children):
                if disconnect:
                    # Suspend only our final synthetic process after the
                    # players have exchanged real chat in this match.
                    host, guest = children[0], children[-1]
                    if not stopped and guest[0].poll() is None and all(
                            "Chinese LAN chat" in p.read_text() for _, p, _ in children):
                        os.killpg(guest[0].pid, signal.SIGSTOP)
                        stopped = True
                    if stopped and not resumed and host[0].poll() is not None:
                        os.killpg(guest[0].pid, signal.SIGCONT)
                        resumed = True
                if time.monotonic() >= deadline:
                    raise AssertionError(f"{name} timed out\n" +
                                         "\n".join(p.read_text()[-700:] for _, p, _ in children))
                if cable:
                    cable.pump()
                else:
                    time.sleep(.03)
            if disconnect:
                assert stopped and resumed
            for i, (child, output, expected) in enumerate(children):
                log = output.read_text()
                if child.returncode != expected or "Sanitizer" in log or "runtime error" in log:
                    raise AssertionError(f"{name}: {child.returncode}, expected {expected}\n{log[-1500:]}")
                if expected:
                    assert f"ra2: LAN {expected} - " in log, log[-1100:]
                if name == "partial mesh":
                    assert "Chinese LAN chat" not in log, log[-1100:]
                    if not i:
                        for seat in (2, 3):
                            assert f"ra2: seat {seat} joined the lobby" in log, log[-1100:]
                        assert ("Check LAN addresses on every computer" in log or
                                "请检查每台电脑的“联机地址”是否完整" in log), log[-1100:]
                if i and expected in (48, 49, 50):
                    reason = {48: "Match starting units", 49: "Match the build off allies setting",
                              50: "Match the tech sites setting"}[expected]
                    assert f"ra2: LAN {expected} - {reason}" in log, log[-1100:]
                if expected in range(20, 29) or expected in (35, 36, 37, 38, 39, 41, 42, 43, 46, 48, 49, 50):
                    assert "Chinese LAN chat" not in log, log[-1100:]
                if disconnect or name == "leave":
                    assert "Chinese LAN chat" in log, log[-1100:]
                    assert "TRIAL WON" not in log and "TRIAL LOST" not in log
                if name.startswith("cancel"):
                    assert "LAN wait cancelled" in log, log[-1100:]
            print(f"LAN {name} OK", flush=True)
        finally:
            for child, _, _ in children:
                if child.poll() is None:
                    try:
                        if stopped and not resumed:
                            os.killpg(child.pid, signal.SIGCONT)
                        os.killpg(child.pid, signal.SIGTERM)
                    except ProcessLookupError:
                        pass
                    child.wait(timeout=5)

    host = ("--host",)
    guest = ("--join",)
    red = host + ("--base-battle",)
    blue = guest + ("--base-battle",)
    field = root / "same map.yrm"
    field.write_bytes(plateau())
    custom = ("--battlefield", field)
    for action, role in (("cancel", host), ("cancel-f12", guest),
                         ("cancel-close", red), ("cancel-click", blue)):
        play(action, (role, action, 0))
    play("no player", (guest, "wait", 27))
    for role in (host, guest):
        play("duplicate " + role[0], (role, "", 26), (role, "other-seat", 26))
    for title, a, b, code in (
            ("mode", host, blue, 20),
            ("map", red, blue + custom, 21),
            ("starts", red + custom, blue + custom + ("--starts", "2", "1"), 22),
            ("credits", red, blue + ("--credits", "15000"), 23),
            ("starting units", red + ("--starting-units", "10"), blue, 48),
            ("build off allies", red, blue + ("--build-off-ally",), 49),
            ("navy", red + ("--naval-support",), blue, 39),
            ("strait vs lake", red + ("--strait",), blue + ("--naval-support",), 21),
            ("redeploy", red + ("--redeploy",), blue, 41),
            ("victory", red + ("--destroy-all",), blue, 42),
            ("crates", red + ("--crates",), blue, 43),
            ("sentry", red + ("--defenses",), blue, 46),
            ("aircraft", red + ("--air-support",), blue, 35),
            ("shield", red, blue + ("--shields",), 36),
            ("engineers", red + ("--engineers",), blue, 37),
            ("tech sites", red + custom + ("--engineers", "--tech-sites"), blue + custom + ("--engineers",), 50),
            ("visibility", red + ("--shroud",), blue + ("--fog",), 24)):
        play(title, (a, "", code), (b, "", code))
    play("leave", (host, "leave", 29), (guest, "leave", 0))
    play("disconnect", (host, "", 30), (guest, "", 30))
    if cable_factory:
        play("missing port", (host, "missing-com", 40))
        return
    three = ("--players", "3")
    four = ("--players", "4")
    play("cancel group", (red + four, "cancel", 0))
    play("partial mesh", (red + three, "partial-mesh", 47), (blue + three, "partial-mesh", 34),
         (blue + three + ("--seat", "3"), "partial-mesh", 34))
    play("two vs three", (red, "", 33), (blue + three, "", 33))
    play("group size", (red + three, "", 33), (blue + four, "", 33))
    mixed = four + ("--computers", "2")
    play("AI count", (red + mixed, "", 33), (blue + four + ("--computers", "1"), "", 33))
    play("AI difficulty", (red + mixed, "", 25), (blue + mixed + ("--difficulty", "hard"), "", 25))
    play("AI seat order", (red + mixed + ("--ai-levels", "easy", "hard"), "", 25),
         (blue + mixed + ("--ai-levels", "hard", "easy"), "", 25))
    play("AI disconnect", (red + mixed, "", 30), (blue + mixed, "", 30))
    play("group seat", (blue + three, "", 32), (blue + three, "other-seat", 32))
    play("group credits", (red + three, "", 23), (blue + three + ("--credits", "15000"), "", 23))
    # Force counts with identical low three bits still need distinct notices.
    play("group starting units", (red + three + ("--starting-units", "1"), "", 48),
         (blue + three + ("--starting-units", "9"), "", 48))
    play("group build off allies", (red + three + ("--build-off-ally",), "", 49), (blue + three, "", 49))
    play("group navy", (red + three + ("--naval-support",), "", 39), (blue + three, "", 39))
    play("group aircraft", (red + three, "", 35), (blue + three + ("--air-support",), "", 35))
    play("group engineers", (red + three, "", 37), (blue + three + ("--engineers",), "", 37))
    play("group teams", (red + three + ("--teams", "1", "1", "0"), "", 38),
         (blue + three + ("--teams", "1", "0", "1"), "", 38))
    # All low bits are zero. Only the high bits distinguish these teams from free-for-all.
    play("group team four", (red + three + ("--teams", "4", "4", "0"), "", 38), (blue + three, "", 38))
    play("group shields", (red + three + ("--shields",), "", 36), (blue + three, "", 36))
    field.write_bytes(group_field())
    play("group tech sites", (red + three + custom + ("--engineers",), "", 50),
         (blue + three + custom + ("--engineers", "--tech-sites"), "", 50))
    play("group starts", (red + three + custom, "", 22),
         (blue + three + custom + ("--starts", "3", "1", "2"), "", 22))
    full = ("--players", "8")
    play("last team", (red + full + ("--teams", "1", "2", "1", "2", "1", "2", "1", "2"), "", 38),
         (blue + full + ("--teams", "1", "2", "1", "2", "1", "2", "1", "0"), "", 38))
    # Only the top bit of Slot differs.
    play("last team four", (red + full + ("--teams", "1", "2", "3", "4", "1", "2", "3", "4"), "", 38),
         (blue + full + ("--teams", "1", "2", "3", "4", "1", "2", "3", "0"), "", 38))
    field.write_bytes(eight_starts())
    play("last starts", (red + full + custom, "", 22),
         (blue + full + custom + ("--starts", "1", "2", "3", "4", "5", "6", "8", "7"), "", 22))
    play("group disconnect", (red + three, "", 30), (blue + three, "", 30),
         (blue + three + ("--seat", "3"), "", 30))


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 lobby ") as tmp:
        check(Path(sys.argv[1]).resolve(strict=True), Path(tmp))
