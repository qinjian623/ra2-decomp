#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check a locally generated and extracted portable bundle without a display."""
import json
from pathlib import Path
import os
import subprocess
import sys
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "native"))
from lan_record_test import match  # noqa: E402
from lan_save_test import match as save_match  # noqa: E402
from mission_movies_test import test as check_cutscenes  # noqa: E402


def check_audio_clients(lib, env):
    if not (lib / "mesa.json").is_file():
        return  # X11-only and PipeWire profiles omit these clients.
    for name in ("libasound.so.2", "libpulse.so.0"):
        # SDL dlopens both, so inspecting the main executable would miss them.
        report = subprocess.check_output(
            [lib / "ld-linux.so.2", "--inhibit-rpath", "", "--inhibit-cache",
             "--library-path", lib, "--list", lib / name],
            env=env, text=True, timeout=10)
        for line in report.splitlines():
            if " => " in line:
                assert line.split(" => ", 1)[1].startswith(str(lib) + "/"), line


def check_bot_skirmish(folder, root, env):
    package = folder / "linux/ai/skirmish"
    files = {p.name for p in package.iterdir()}
    assert files == {"__init__.py", "__main__.py", "game.py", "commander.py", "economy.py",
                     "maneuvers.py", "mining.py", "operations.py", "support.py",
                     "rendezvous.py", "volley.py",
                     "rl.py", "features.py", "journal.py", "watch.py", "watch.html", "benchmark.py",
                     "runner.py", "example.py", "pyproject.toml", "tactics.py", "video.py", "README.md"}, files
    assert all(p.is_file() and not p.is_symlink() for p in package.iterdir())
    assert "(linux/ai/skirmish/README.md)" in (folder / "README.md").read_text(encoding="utf-8")
    watch = [folder / "ra2", "--watch-skirmish"]
    help_text = subprocess.check_output([*watch, "--help"], cwd=root, env=env, text=True, timeout=15)
    assert "--export" in help_text and "--open" in help_text, help_text
    journal = root / "对局.jsonl"
    journal.write_text('{"format":"ra2.battle.v1","players":[{"state":{"frame":0}}],"frame":0}\n', encoding="utf-8")
    subprocess.run([*watch, journal.name, "--export", "回放.html"], cwd=root, env=env, check=True, timeout=15)
    assert 'id="archive-0"' in (root / "回放.html").read_text(encoding="utf-8")

    # Invoke the moved Python package from a different directory. An invalid
    # install must reach the bundled engine without needing any retail files.
    command = [folder / "ra2", "--bot-skirmish"]
    help_text = subprocess.check_output([*command, "--help"], cwd=root, env=env, text=True, timeout=15)
    assert all(flag in help_text for flag in ("--game-dir", "--list-maps", "--record", "--video",
                                              "--player", "--enemy", "--list-countries", "--strategy",
                                              "--follow", "commando", "rally", "volley")), help_text
    missing = Path("未安装 游戏")
    result = subprocess.run([*command, "--game-dir", missing, "--list-maps"], cwd=root, env=env,
                            capture_output=True, text=True, timeout=30)
    assert result.returncode == 1 and "ra2: cannot open installation directory" in result.stderr, result
    assert not (root / missing).exists()
    # Confirm the bundle's loader settings cannot silently override a
    # deliberately selected launcher from another build.
    alternate = root / "different engine"
    alternate.write_text("#!/bin/sh\nset -eu\n"
                         "test -z \"${RA2_BUILD_DIR-}\" && test -z \"${RA2_LINUX_DEPS-}\" || exit 42\n"
                         "echo '@SKIRMISH []'\n", encoding="utf-8")
    alternate.chmod(0o700)
    subprocess.run([*command, "--game-dir", root, "--engine", alternate, "--list-maps"],
                   cwd=root, env=env, check=True, timeout=15)


def check_bot(folder, root, env):
    files = {p.name for p in (folder / "linux/ai").iterdir() if p.is_file()}
    assert files == {"__init__.py", "fixtures.py", "ra2_env.py", "demo.py",
                     "scout.py", "train_scout.py", "replay.py", "replay.template.html", "README.md"}, files
    # Run the standard-library demo outside the moved bundle. No source
    # checkout, installed Python package or explicit engine path is needed.
    record = Path("机器人 轨迹")
    report = subprocess.check_output([folder / "ra2", "--bot", "--seeds", "12345", "--record", record],
                                     cwd=root, env=env, text=True, timeout=180)
    result = json.loads(report)
    assert result["seed"] == 12345 and result["queued"] > 0 and result["frame"] > 0, result
    assert result["result"] in ("victory", "defeat", "draw", "time_limit"), result
    with (root / record / "player-12345.jsonl").open(encoding="utf-8") as trajectory:
        header, first, second = (json.loads(trajectory.readline()) for _ in range(3))
    assert header["seed"] == result["seed"] and header["geometry"]["cells"]
    assert first["obs"]["frame"] == 0 and second["obs"]["frame"] == first["info"]["advanced"] > 0
    assert not (root / record / "labels-12345.jsonl").exists()
    paired = Path("自主 对战")
    report = subprocess.check_output([folder / "ra2", "--bot", "--self-play", "--record", paired, "--labels"],
                                     cwd=root, env=env, text=True, timeout=180)
    duel = json.loads(report)
    assert {duel[side]["result"] for side in ("red", "blue")} == {"victory", "defeat"}, duel
    subprocess.run([folder / "ra2", "--bot-replay", paired / "player-12345-red.jsonl",
                    paired / "labels-12345-red.jsonl", "-o", paired / "回放.html"],
                   cwd=root, env=env, check=True, timeout=30)
    page = (root / paired / "回放.html").read_text(encoding="utf-8")
    assert "@@REPLAY_DATA@@" not in page and '"seed":12345' in page
    print(f"Portable bot: {result['queued']} queued orders in {result['frame']} frames", flush=True)


def check(folder):
    launcher = folder / "ra2"
    for track in ("TRIAL01.WAV", "TRIAL02.WAV"):
        with (folder / "build/game32/trial-score" / track).open("rb") as source:
            assert source.read(4) == b"RIFF"
    with tempfile.TemporaryDirectory(prefix="ra2 portable ") as tmp:
        root = Path(tmp)
        game = root / "演练 数据"
        game.mkdir()
        env = dict(PATH=os.environ["PATH"], HOME=tmp, XDG_CONFIG_HOME=str(root / "config"),
                   XDG_DATA_HOME=str(root / "data"), TMPDIR=tmp, LC_ALL="C.UTF-8",
                   SDL_AUDIO_DRIVER="dummy", SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
                   RA2_CONFIG_READONLY="1", RA2_BUILD_DIR="/missing", RA2_LINUX_DEPS="/missing")
        subprocess.run(["sha256sum", "-c", "--quiet", "SHA256SUMS"], cwd=folder, env=env, check=True)

        check_audio_clients(folder / "build/linux-deps/multilib/usr/lib32", env)

        def run(*args):
            subprocess.run([launcher, *args], cwd=root, env=env, check=True, timeout=180)

        version = subprocess.check_output([launcher, "--low-cpu", "--version"], cwd=root, env=env, text=True, timeout=15)
        assert "ra2 Linux x86, engine 1.001, product 1.11" in version, version
        check_bot_skirmish(folder, root, env)
        check_bot(folder, root, env)
        # The short launcher must work outside the installation directory.
        river = subprocess.check_output([folder / "play-river", "--self-test"], cwd=root,
                                        env=dict(env, RA2_TEST_HUT="river"), text=True, timeout=135)
        for line in ("2 bridge repair huts", "2 neutral tech sites", "18 trees and 2 shelters",
                     "Probe model ROVER", "24 low bridge cells", "scout crossed OK"):
            assert line in river, (line, river[-600:])
        print("River: original trial art, save, load, engineer repair and crossing OK", flush=True)
        menu = root / "data/applications/ra2-decomp-trials.desktop"
        run("--install-desktop")
        assert b"./play-river" in menu.read_bytes() and b"--low-cpu --language zh" in menu.read_bytes()
        run("--remove-desktop")
        assert not menu.exists()
        run("--self-test")
        run("ra2-preview", "--test")
        resources = subprocess.check_output([launcher,"--low-cpu","--language","en",
                                             "--game-dir",folder/"examples/combined","--list-resources"],
                                            cwd=root, env=env, text=True, timeout=30)
        assert "CAMEO.PAL\tReadable\tPalettes\t." in resources, resources[:1200]
        assert "MNSCRNL.SHP\tNot found\tInterface images\t-" in resources, resources[:1200]
        run("--game-dir", folder / "examples/buildings", "--image", "BUILDUP.SHP", "--self-test")
        for example, labels in (("combined", ("Local unit art (19)", "Works=", "Kite=TWIN", "file=BARGE.VXL")),
                                ("buildings", ("Hub=OUTPOST", "buildup=BUILDUP.SHP", "cameo=POSTICON.SHP")),
                                ("units", ("Walker=BEACON", "Walker=MENDER", "file=TWIN.VXL")),
                                ("rover", ("Probe=ROVER", "barrel=ROVERBARL.VXL"))):
            listing = subprocess.check_output([launcher, "--low-cpu", "--game-dir", folder/"examples"/example,
                                               "--list-unit-art"], cwd=root, env=env, text=True, timeout=30)
            assert all(label in listing for label in labels), listing
        units = folder / "examples/units"
        run("--game-dir", units, "--image", "BEACON.SHP", "--self-test")
        art_ini = root / "本地图片 选择.ini"
        art_ini.write_bytes(b"[UnitArt]\nWalker=BEACON\nFixer=MENDER\nKite=TWIN\n")
        run("--game-dir", units, "--mission-test", "--art-config", art_ini, "--example", "harbour", "--self-test")
        run("--game-dir", units, "--voxel", "TWIN.VXL", "--self-test")
        run("--low-cpu", "--game-dir", game, "--self-test", "--menu")
        run("--mission-test", "--self-test", "--language", "zh")
        # The main binary launches the same child as the menu after changing
        # directory. Calling the wrapper directly would skip that second launch.
        scout = subprocess.check_output([launcher, "--low-cpu", "--game-dir", folder / "examples/rover",
                                         "--mission-test", "--self-test"], cwd=root, env=env, text=True, timeout=90)
        assert "Probe model ROVER, turret 1, barrel 1, draws " in scout and "draws 0" not in scout, scout[-500:]
        buildings = subprocess.check_output([launcher, "--low-cpu", "--game-dir", folder / "examples/buildings",
                                             "--mission-test", "--production", "--self-test"],
                                            cwd=root, env=env, text=True, timeout=90)
        for label in ("Hub building OUTPOST", "Post buildup BUILDUP", "Post cameo"):
            assert any(label in line and "draws 0" not in line for line in buildings.splitlines()), buildings[-700:]
        run("--game-dir", game, "--mission-test", "--production", "--self-test")
        run("--mission-test", "--production", "--engineers", "--shields", "--self-test")
        run("--mission-test", "--production", "--engine-sidebar", "--engineers", "--shields",
            "--language", "zh", "--self-test")
        run("--mission-test", "--production", "--shields", "--self-test")
        run("--game-dir", game, "--mission-test", "--campaign", "--language", "zh", "--self-test")
        missions = root / "渡口 2"
        run("--mission-test", "--export-campaign", missions)
        run("--game-dir", missions, "--mission-test", "--campaign", "missions.campaign", "--self-test")
        scenario = root / "任务 1.map"
        run("--mission-test", "--export-scenario", scenario)
        run("--mission-test", "--scenario", scenario, "--self-test", "--language", "zh")
        # Use VQA only here. FFmpeg is optional on the destination computer.
        scenes = root / "通讯 测试"
        scenes.mkdir()
        check_cutscenes(launcher, scenes, False, triggered=True)
        for example in ("outpost", "harbour", "sentry", "training", "escort", "relief"):
            assert (folder / "examples" / (example + ".map")).is_file()
            if example == "harbour":
                log = subprocess.check_output([launcher, "--game-dir", units, "--mission-test", "--example", example,
                                                "--self-test", "--language", "zh"], cwd=root, env=env, text=True, timeout=90)
                for label in ("Fixer infantry MENDER", "Kite model TWIN"):
                    assert any(label in line and "draws 0" not in line for line in log.splitlines()), log[-700:]
            else:
                run("--game-dir", game, "--mission-test", "--example", example, "--self-test", "--language", "zh")
        run("--mission-test", "--skirmish", "--side", "blue", "--self-test")
        run("--game-dir", game, "--mission-test", "--flight", "--engine-sidebar", "--resolution", "1280x720",
            "--language", "zh", "--self-test")
        run("--game-dir", folder/"examples/combined", "--mission-test", "--naval", "--engine-sidebar", "--self-test")
        run("--mission-test", "--base-battle", "--self-test")
        run("--mission-test", "--engine-skirmish", "--players", "2", "--language", "zh", "--self-test")
        subprocess.run([launcher, "--low-cpu", "--mission-test", "--engine-skirmish", "--players", "2",
                        "--shields", "--language", "zh", "--self-test"], cwd=root, check=True, timeout=180,
                       env=dict(env, RA2_TEST_RANDOM_PICKER="islands", RA2_CONFIG_READONLY="0"))
        assert (root / "data/ra2-decomp/maps/Field-8P-122-Islands.map").is_file()
        run("--mission-test", "--base-battle", "--redeploy", "--destroy-all", "--self-test")
        run("--mission-test", "--base-battle", "--crates", "--naval-support", "--self-test")
        run("--mission-test", "--base-battle", "--players", "8", "--teams", "1", "2", "1", "2", "1", "2", "1", "2",
            "--engine-sidebar", "--air-support", "--naval-support", "--engineers", "--shields", "--self-test")
        run("--mission-test", "--base-battle", "--players", "3", "--fog", "--engine-sidebar", "--self-test")
        recording = root / "雾中对战 1.rec"
        run("--game-dir", game, "--mission-test", "--base-battle", "--air-support", "--side", "blue",
            "--players", "4", "--engine-sidebar", "--fog", "--record-file", recording, "--self-test")
        if not recording.is_file() or not recording.stat().st_size:
            raise SystemExit("Missing recording from the relocated bundle")
        run("--mission-test", "--replay-file", recording, "--self-test")
        islands = root / "离岸 群岛.yrm"
        run("--low-cpu", "--mission-test", "--export-map", islands, "--players", "2", "--seed", "113", "--islands")
        run("--low-cpu", "--game-dir", game, "--mission-test", "--base-battle", "--naval-support",
            "--starts", "2", "1", "--battlefield", islands, "--language", "zh", "--self-test")
        run("--low-cpu", "--game-dir", root, "--mission-test", "--engine-skirmish",
            "--battlefield", islands.name, "--language", "zh", "--self-test")
        fleet = root / "四岛 联队.yrm"
        run("--low-cpu", "--mission-test", "--export-map", fleet, "--players", "4", "--seed", "117", "--islands")
        run("--low-cpu", "--mission-test", "--base-battle", "--players", "4", "--teams", "1", "1", "2", "2",
            "--naval-support", "--engine-sidebar", "--battlefield", fleet, "--self-test")
        field = root / "随机 战场.map"
        seed, rebuilt = root / "湖泊 配置.SED", root / "还原.yrm"
        run("--low-cpu", "--mission-test", "--export-map", field, "--players", "2", "--seed", "123",
            "--lake", "--map-size", "large", "--ore-density", "52", "--save-seed", seed)
        run("--low-cpu", "--mission-test", "--export-map", rebuilt, "--seed-file", seed)
        if rebuilt.read_bytes() != field.read_bytes():
            raise SystemExit("SED import changed the generated map")
        run("--mission-test", "--base-battle", "--battlefield", field, "--self-test")
        bundle = root / "战场合集.zip"
        with ZipFile(bundle, "x", ZIP_DEFLATED) as archive:
            archive.write(field, "地图/" + field.name)
        loose = field.rename(root / "联机 战场.map")
        run("--check-map", bundle)
        run("--mission-test", "--base-battle", "--battlefield", f"{bundle}:{field.name}", "--self-test")
        match(launcher, root / "联机 回放", args=("--base-battle", "--starting-units", "5"),
              bundle_env=env, follow=True)
        save_match(launcher, root / "联机 续局", ("--battlefield", str(loose)),
                   bundle_env=env, listed=True)
        if any(game.iterdir()):
            raise SystemExit("Unexpected files in the game directory")


if __name__ == "__main__":
    if len(sys.argv) != 2:
        raise SystemExit(f"Usage: {sys.argv[0]} /path/to/ra2-linux")
    check(Path(sys.argv[1]).resolve(strict=True))
