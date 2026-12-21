#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise object-specific attack events and ownership changes in a draft mission."""
import argparse
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory


# The scenario exercise selects the red scout and attacks the first non-red
# vehicle. Two neutral scouts stay apart from the fight. At three seconds only
# the scout carrying tag 12 should join the player. Tag 14 must never fire.
OBJECTIVES = """[VariableNames]
10=Hit,0
[Triggers]
00000001=TeamA,<none>,Hit,0,1,1,1,0
00000002=TeamA,<none>,Join,0,1,1,1,0
00000003=TeamA,<none>,Finish,0,1,1,1,0
00000004=TeamA,<none>,Wrong target,0,1,1,1,0
[Tags]
00000011=0,Hit,00000001
00000012=0,Join,00000002
00000013=0,Finish,00000003
00000014=0,Wrong target,00000004
[Events]
00000001=1,6,0,0
00000002=1,47,0,3
00000003=1,47,0,8
00000004=1,6,0,0
[Actions]
00000001=1,56,0,10,0,0,0,0,A
00000002=1,14,0,0,0,0,0,0,A
00000003=2,28,0,12,0,0,0,0,A,1,0,0,0,0,0,0,A
00000004=1,2,0,0,0,0,0,0,A
[Units]
0=Home,Probe,256,19,20,128,Guard,None,0,-1,0,-1,1,0,0
1=Away,Probe,256,22,21,0,Guard,00000011,0,-1,0,-1,1,0,0
2=Neutral,Probe,256,12,16,0,Sleep,00000012,0,-1,0,-1,1,0,0
3=Neutral,Probe,256,16,12,0,Sleep,00000014,0,-1,0,-1,1,0,0
"""


def check_history(rows):
    # Recording::trace emits RTTI_UNIT records as type.owner.x.y.z.hp.mission.limbo.
    first_hit = joined = initial_hp = None
    for row in rows:
        fields = row.split()
        frame = int(fields[2])
        hit = int(fields[fields.index("flags") + 1])
        vehicles = {}
        for token in fields:
            if token.startswith("1."):
                _, owner, x, y, _, hp, _, limbo = map(int, token.split("."))
                if not limbo and hp > 0:
                    vehicles[x // 256, y // 256] = owner, hp
        assert vehicles[(16, 12)][0] == 2, row
        owner = vehicles[(12, 16)][0]
        if frame < 3 * 15:
            assert owner == 2, row
        elif owner == 0 and joined is None:
            joined = frame
        assert owner == (2 if joined is None else 0), row
        if first_hit is None:
            enemy, hp = vehicles[(22, 21)]
            assert enemy == 1, row
            if initial_hp is None:
                initial_hp = hp
            if hit:
                assert hp < initial_hp, row
                first_hit = frame
        else:
            assert hit, row
    assert first_hit and joined and joined < 8 * 15, (first_hit, joined)
    print(f"Mission event 6 on a live enemy at frame {first_hit}, action 14 on one scout at frame {joined}")


def test(game, folder):
    root = folder / "转交侦察车"
    root.mkdir()
    env = {k: v for k, v in os.environ.items() if not k.startswith("RA2_TEST_")}
    env.update(SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               XDG_CONFIG_HOME=str(folder / "config"), XDG_DATA_HOME=str(folder / "data"),
               RA2_CONFIG_READONLY="1")

    def run(*args, status=0):
        done = subprocess.run([game, "--game-dir", root, "--mission-test", *args], cwd=folder, env=env,
                              stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                              errors="replace", timeout=120)
        log = done.stdout
        if done.returncode != status or any(s in log for s in ("Sanitizer", "runtime error:", "Traceback")):
            raise AssertionError((args, done.returncode, log[-1400:]))
        return log

    draft = root / "接应.map"
    run("--export-scenario", draft.name)
    sample = draft.read_text(encoding="utf-8")
    mission = sample[:sample.index("[Briefing]")] + OBJECTIVES + sample[sample.index("[Structures]"):]
    play = ("--scenario", draft.name, "--self-test")
    for old, new, error in (
            ("00000001=1,6,0,0", "00000001=1,6,0,1", "Events/00000001"),
            ("00000002=1,14,0,0", "00000002=1,14,0,4", "Actions/00000002"),
            ("Guard,00000011", "Guard,None", "Events/00000001 needs a tag"),
            ("Sleep,00000012", "Sleep,None", "Actions/00000002 needs a tag")):
        # Even a tag on the exact starting cell cannot replace the object's tag.
        cells = "[CellTags]\n21022=00000011\n16012=00000012\n"
        draft.write_text(mission.replace(old, new) + "\n" + cells, encoding="utf-8")
        log = run(*play, status=2)
        assert error in log, log[-1200:]

    draft.write_text(mission, encoding="utf-8")
    recording = folder / "接应.rec"
    log = run(*play, "--record-file", recording)
    assert "scenario MISSION COMPLETE" in log and ", flags 1 1" in log, log[-1200:]
    history = [s for s in log.splitlines() if s.startswith("step ")]
    check_history(history)
    replay = run(*play, "--replay-file", recording)
    assert "playback finished" in replay, replay[-1200:]
    assert history == [s for s in replay.splitlines() if s.startswith("step ")]


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game", type=Path)
    args = parser.parse_args()
    with TemporaryDirectory(prefix="ra2 mission objects ") as directory:
        test(args.game.resolve(), Path(directory))
