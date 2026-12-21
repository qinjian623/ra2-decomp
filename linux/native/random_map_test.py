# SPDX-License-Identifier: GPL-3.0-or-later
"""Check the .SED generator, map discovery, preview and gameplay."""
from configparser import ConfigParser
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


def check(exe, root, islands):
    game = root / "空目录"
    game.mkdir()
    data = root / "用户 数据"
    fields = data / "ra2-decomp" / "maps"
    fields.mkdir(parents=True)
    profile = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(data),
                   XDG_CONFIG_HOME=str(root / "cfg"), SDL_VIDEO_DRIVER="dummy",
                   SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1")

    def run(*args, error=None, coastal=False):
        cmd = [exe, "--game-dir", game, *args]
        env = dict(profile, RA2_TEST_SHORE="1") if coastal else profile
        result = subprocess.run(cmd, cwd=root, env=env, timeout=120,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        log = result.stdout
        if (result.returncode != (2 if error else 0) or (error and error not in log)
                or any(x in log for x in ("Sanitizer", "runtime error:", "Traceback"))):
            raise AssertionError(f"{args} returned {result.returncode}\n{log[-1700:]}")
        return log

    def generate(name, players, seed, *features):
        target = fields / name
        log = run("--mission-test", "--export-map", target, "--players", str(players), "--seed", str(seed), *features)
        if "--islands" in features:
            assert f"{players} separate starting islands" in log, log[-700:]
        ini = ConfigParser(interpolation=None, delimiters=("=",))
        ini.read(target, encoding="ascii")
        assert ini["Map"]["TrialTileSet"] == "1"
        assert int(ini["Basic"]["MaxPlayer"]) == players
        assert int(ini["Header"]["NumberStartingPoints"]) == players
        assert len({int(ini["Waypoints"][str(i)]) for i in range(players)}) == players
        assert not set(ini.sections()).intersection({"Units", "Infantry", "Aircraft", "Structures"})
        for section in ("IsoMapPack5", "OverlayPack", "OverlayDataPack", "PreviewPack"):
            assert ini[section], (target, section)
        return target

    if islands:
        run("--mission-test", "--islands", error="requires --export-map")
        run("--mission-test", "--export-map", fields / "bad.map", "--lake", "--islands",
            error="not allowed with argument --lake")
        assert not (fields / "bad.map").exists()
        # Seed 123 has no room for the second dock. Reproduce the next
        # suitable map, including preview, without saving the rejected one.
        retry = generate("重试.map", 2, 123, "--islands")
        assert retry.read_bytes() == generate("下一张.yrm", 2, 124, "--islands").read_bytes()
        field = generate("Field-2P-113-Islands.map", 2, 113, "--islands")
        info = run("--check-map", field)
        assert re.search(r"[1-9]\d* water cells, [1-9]\d* beach cells", info), info
        assert field.name in run("--list-content")
        run("--map", field, "--self-test")
        base = ("--mission-test", "--base-battle", "--battlefield", field, "--self-test")
        run(*base, error="no land route between starting points")
        # With reversed starts, a barracks borders a strip of beach.
        for order in (("1", "2"), ("2", "1")):
            log = run(*base, "--naval-support", "--starts", *order)
            assert "AI landing attack OK" in log, log[-700:]
        # The AI's first 5x5 naval site on this map has its upper-left
        # cell in bounds but clips the diagonal edge of the playable area.
        edge = generate("沿边.map", 2, 5555, "--islands")
        fleet = run("--mission-test", "--base-battle", "--battlefield", edge, "--self-test", "--naval-support")
        assert "AI landing attack OK" in fleet, fleet[-700:]
        log = run(*base, "--air-support")
        assert "in-flight load, player and AI attacks, restart OK" in log, log[-700:]
        # On the two five-player seeds the original ore patch queue
        # exhausted its capacity before it reached the last land cell.
        for n, seed in ((3, 119), (4, 117), (5, 100), (5, 101), (6, 118), (7, 100), (8, 122)):
            board = generate(f"Field-{n}P-{seed}-Islands.map", n, seed, "--islands")
            if (n, seed) in ((3, 119), (4, 117), (6, 118), (8, 122)):
                flags = ["--mission-test", "--base-battle", "--battlefield", board, "--self-test",
                         "--naval-support", "--players", str(n)]
                teams = {3: (1, 1, 2), 4: (1, 1, 2, 2), 8: (1, 2) * 4}.get(n)
                if teams:
                    flags += ["--teams", *map(str, teams)]
                if n == 3:
                    flags += ["--starts", "3", "2", "1"]
                if n == 4:
                    flags.append("--engine-sidebar")
                log = run(*flags)
                assert f"{n} separate land areas, ferry route enabled" in log, log[-700:]
                boarded = re.findall(r"seat (\d+) embarked infantry (\d+)", log)
                assert {int(seat) for seat, _ in boarded} == set(range(2, n + 1)), log[-700:]
                strike = re.search(r"landing from seat (\d+) hit enemy seat (\d+)\n"
                                   r"ra2: AI landing attack OK, infantry (\d+) hit building", log)
                assert strike and (strike[1], strike[3]) in boarded, log[-700:]
                attacker, enemy = int(strike[1]) - 1, int(strike[2]) - 1
                assert attacker != enemy and (not teams or teams[attacker] != teams[enemy]), log[-700:]
            if (n, seed) in ((5, 100), (8, 122)):
                log = run("--mission-test", "--base-battle", "--battlefield", board, "--self-test",
                          "--air-support", "--players", str(n))
                assert f"{n} separate land areas, aircraft enabled" in log, log[-700:]
                assert "in-flight load, player and AI attacks, restart OK" in log, log[-700:]
        assert not list(game.iterdir())
        print("ra2: generated islands, 2/3/4/6/8 player ferry landings and 2/5/8 player air battles OK")
        return

    field = generate("Field-2P-123.map", 2, 123)
    expected = field.read_bytes()
    assert generate("同一张 地图.map", 2, 123).read_bytes() == expected
    assert generate("另一张.map", 2, 124).read_bytes() != expected
    run("--mission-test", "--export-map", field, "--seed", "7", error="map already exists")
    assert field.read_bytes() == expected
    for number in ("65536", "-1"):
        run("--mission-test", "--export-map", fields / "bad.map", "--seed", number, error="0 and 65535")
    assert not (fields / "bad.map").exists()
    run("--mission-test", "--seed", "42", error="requires --export-map")
    run("--mission-test", "--export-map", fields / "test.map", "--base-battle", error="only writes")
    for n, seed in ((4, 0), (8, 65535)):
        larger = generate(f"Field-{n}P-{seed}.map", n, seed)
        run("--check-map", larger)
    run("--mission-test", "--lake", error="requires --export-map")
    assert "0 water cells, 0 beach cells" in run("--check-map", field)
    lake = generate("湖岸.map", 2, 123, "--lake")
    assert lake.read_bytes() != expected
    # Only the map is retained. No theater or TMP files should be needed
    # when the generated field is moved to a second machine.
    copy = root / "moved.yrm"
    copy.write_bytes(lake.read_bytes())
    info = run("--check-map", copy)
    assert re.search(r"[1-9]\d* water cells, [1-9]\d* beach cells", info), info
    run("--terrain", copy, "--self-test")
    water_log = run("--mission-test", "--base-battle", "--naval-support", "--battlefield", copy, "--self-test")
    assert "save, load, mining and AI attack OK" in water_log, water_log[-700:]
    for panel in ((), ("--engine-sidebar",)):
        fleet = run("--mission-test", "--base-battle", "--battlefield", copy, "--redeploy",
                    "--naval-support", *panel, "--self-test", coastal=True)
        hint = re.search(r"F4 shows a coastal base at \((\d+), (\d+)\) and shipyard", fleet)
        assert hint and f"yard moved from 66,126 to {hint[1]},{hint[2]}" in fleet, fleet[-600:]
        assert "in-motion load, hovercraft and restart OK" in fleet
    assert field.name in run("--list-content")
    run("--map", field, "--self-test")
    log = run("--mission-test", "--base-battle", "--battlefield", field, "--self-test")
    assert "save, load, mining and AI attack OK" in log, log[-700:]
    record = root / "录像.rec"
    run("--mission-test", "--base-battle", "--battlefield", larger, "--self-test", "--language", "zh",
        "--players", "8", "--starts", *map(str, range(8, 0, -1)), "--record-file", record)
    run("--mission-test", "--replay-file", record, "--battlefield", larger, "--self-test", "--language", "en")
    assert field.read_bytes() == expected
    assert not list(game.iterdir())
    print("ra2: generated maps, seed repeatability, preview and 8-player replay OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 map ") as tmp:
        check(Path(sys.argv[1]).resolve(strict=True), Path(tmp), "--islands" in sys.argv[2:])
