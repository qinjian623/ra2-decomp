#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise neutral sites on imported battlefields and in repeated chapters."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZipFile

sys.dont_write_bytecode = True
from trial_civilian_test import town
from trial_terrain_test import theater


def field():
    # Some tempting entries have bad owners or hit another site's footprint,
    # a starting position, trees, ore, an existing house or a bridge.
    rows = [
        ("Neutral", "CAOILD", 256, 46, 54),
        ("Neutral", "cathosp", 192, 49, 53),
        ("neutral", "CAMACH", 256, 52, 47),
        ("TeamA", "CAOILD", 256, 46, 52),
        ("Neutral", "CAOILD1", 256, 41, 47),
        ("Neutral", "CAOILD", 0, 43, 47),
        ("Neutral", "CAOILD", 256, 50, 54),
        ("Neutral", "CATHOSP", 256, 43, 43),
        ("Neutral", "CAMACH", 256, 49, 51),
        ("Neutral", "CAOILD", 256, 39, 49),
        ("Neutral", "CAOILD", 256, 49, 45),
        ("Neutral", "CAOILD", 256, 54, 57),
    ]
    return town() + "".join(
        f"{i}={owner},{kind},{health},{x},{y},0,None,0,0,1,0,0,None,None,None,0,0\n"
        for i, (owner, kind, health, x, y) in enumerate(rows, 3)).encode("ascii")


def test(exe, root):
    launcher = Path(__file__).resolve().with_name("mission_test.py")
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
               RA2_CONFIG_READONLY="0", XDG_CONFIG_HOME=str(root / "config"), XDG_DATA_HOME=str(root / "data"))
    for key in ("RA2_TEST_TRIAL_STORE", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT", "RA2_TEST_NEUTRAL"):
        env.pop(key, None)
    theater(root, art=True)
    board = root / "港湾.yrm"
    board.write_bytes(field())

    def run(*args, error=None, **settings):
        command = [sys.executable, launcher, "--interactive", exe, *args]
        proc = subprocess.run(command, cwd=root, env=dict(env, **settings), stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, timeout=150, errors="replace", text=True)
        log = proc.stdout
        if (proc.returncode != (2 if error else 0) or (error and error not in log) or
                any(msg in log for msg in ("runtime error:", "Sanitizer", "Traceback"))):
            raise AssertionError(f"{args} returned {proc.returncode}, expected {error}\n{log[:400]}\n{log[-1400:]}")
        return log

    def steps(log):
        return [line for line in log.splitlines() if line.startswith("step ")]

    common = ("--self-test", "--battlefield", board)
    base = (*common, "--base-battle", "--engineers")
    replay = root / "中立设施.rec"
    capture = run(*base, "--tech-sites", "--language", "zh", "--record-file", replay)
    assert "3 neutral tech sites" in capture, capture[:800]
    assert "3 trees and 2 shelters, 3 skipped" in capture
    play = run(*common, "--language", "en", "--replay-file", replay)
    assert "3 neutral tech sites" in play, play[:800]
    assert len(steps(capture)) > 35 and steps(capture) == steps(play)
    # The Python launcher chooses the directory. The engine then resolves
    # the outer ZIP name, and the reader selects the Chinese member.
    maps = root / "Карты"
    maps.mkdir()
    theater(maps, art=True)
    with ZipFile(maps / "Été.ZiP", "w") as package:
        package.writestr("港湾.yrm", field())
    typed = str(root / "карты" / "ÉTÉ.zip") + ":港湾.YRM"
    assert steps(capture) == steps(run("--self-test", "--battlefield", typed, "--replay-file", replay))
    (root / "КАРТЫ").mkdir()
    run("--self-test", "--battlefield", typed, "--replay-file", replay, error="map directory not found")

    def buildings(log):
        return {(int(x) // 256, int(y) // 256): int(hp) for x, y, hp in
                re.findall(r" 6\.2\.(\d+)\.(\d+)\.\d+\.(\d+)\.", steps(log)[0])}

    houses = {(50, 46): 320, (52, 51): 240}
    installed = dict(houses)
    installed.update({(46, 54): 400, (49, 53): 300, (52, 47): 400})
    assert buildings(capture) == installed, buildings(capture)
    old = run(*base, "--record-file", root / "旧规则.rec")
    assert "neutral tech sites" not in old and buildings(old) == houses
    # Maps predating this option did not include these objects in gameplay.
    # Omitting them must only invalidate a replay that imported the sites.
    board.write_bytes(town())
    assert steps(old) == steps(run(*common, "--replay-file", root / "旧规则.rec"))
    run(*common, "--replay-file", replay, error="same battlefield and trial rules")
    board.write_bytes(field())
    log = run(*base, "--tech-sites", RA2_TEST_TRIAL_STORE="write")
    assert "disk test write OK" in log
    save, = (root / "data/ra2-decomp/trials").glob("*.zip")
    with ZipFile(save) as archive:
        assert json.loads(archive.getinfo("turn.sav").comment)["rules"]["tech_sites"] is True
    resumed = run("--self-test", "--load-save", save.stem, "--game-dir", root)
    assert "resumed save at frame 35" in resumed and "3 neutral tech sites" in resumed
    print(f"tech sites on imported map, {len(steps(play))} replay frames and save OK", flush=True)

    mission = root / "河边设施.map"
    run("--export-scenario", mission, "--battlefield", board)
    script = mission.read_text("utf-8").replace("[Battlefield]", "[Battlefield]\nImportSites=yes")
    story = ("--self-test", "--scenario", mission)
    mission.write_text(script, encoding="utf-8")
    run(*story, error="requires Technology/Sites=yes")
    script += "\n[Technology]\nEngineers=yes\nSites=yes\nDefenses=yes\n"
    mission.write_text(script.replace("ImportSites=yes", "ImportSites=bad"), encoding="utf-8")
    run(*story, error="Battlefield/ImportSites")
    mission.write_text(script, encoding="utf-8")
    imported = run(*story, "--record-file", root / "单关.rec")
    assert "scenario MISSION COMPLETE" in imported and buildings(imported) == installed, imported[:700]
    # The same underlying map is cached in all three chapters. Each one
    # must honor its own settings and give its written units first choice.
    other = root / "营地.map"
    other.write_text(script.replace("ImportSites=yes", "ImportSites=no"), encoding="utf-8")
    third = root / "援军.map"
    third.write_text(script.replace("[Units]", "[Units]\n9=Home,Probe,256,50,54,128,Guard,None,0,-1,0,-1,1,0,0"),
                     encoding="utf-8")
    manifest = root / "过河.campaign"
    manifest.write_text(f"[Missions]\n1={mission.name}\n2={other.name}\n3={third.name}\n", encoding="utf-8")
    log = run("--self-test", "--campaign", manifest, "--record-file", root / "战役.rec")
    assert "scenario CAMPAIGN COMPLETE" in log
    assert re.findall(r"(\d+) neutral tech sites", log) == ["3", "2"], log[:900]
    print("shared mission field imports and explicit unit placement OK", flush=True)

if __name__ == "__main__":
    with TemporaryDirectory(prefix="Linux tech sites ") as tmp:
        test(Path(sys.argv[1]).resolve(strict=True), Path(tmp))
