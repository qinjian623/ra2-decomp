#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Reopen a save selected from the main menu in a new engine process."""
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

sys.dont_write_bytecode = True
from base_map_test import four_corners, plateau  # noqa: E402
from battlefield_reference import split_reference, valid_map_name  # noqa: E402
from startup_test import archive as make_archive  # noqa: E402


def check(exe, root):
    env = dict(os.environ, XDG_DATA_HOME=str(root / "data"), XDG_CONFIG_HOME=str(root / "config"),
               SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software")
    saves = root / "data" / "ra2-decomp" / "trials"
    game = root / "任务 1"
    counter = 0

    def run(*args, code=0, **variables):
        command = [exe, "--mission-test", *args]
        result = subprocess.run(command, cwd=root, env=dict(env, **variables), capture_output=True,
                                text=True, timeout=65)
        text = result.stdout + result.stderr
        if (result.returncode != code or any(s in text for s in ("Sanitizer", "runtime error:", "Traceback"))):
            raise AssertionError(f"{args} returned {result.returncode}\n{text[-1400:]}")
        return text if code else result.stdout

    def new(name, kind, source, *args, expected_start=None):
        nonlocal counter
        options = {"RA2_TEST_SLOT": name} if name else {}
        saved = run("--self-test", "--language", "zh", *args, RA2_TEST_TRIAL_STORE="write",
                    RA2_CONFIG_READONLY="0", **options)
        assert "disk test write OK" in saved
        if expected_start:
            assert expected_start in saved, saved[:1200]
        rows = run("--list-saves").splitlines()
        counter += 1
        assert len(rows) == counter, rows
        _, listed, label, filename, identifier = rows[0].split("\t")
        assert (listed, label, filename) == (kind, name or "/F6", source), rows[0]
        return identifier

    def resume(identifier, frame, *args):
        text = run("--load-save", identifier, "--resolution", "1280x720", "--language", "en",
                   "--self-test", *args)
        assert "trial display 1280x720" in text and f"resumed save at frame {frame}, paused 1" in text
        return text

    assert not run("--list-saves") and not saves.exists()
    run("--export-campaign", game)
    river = new("过桥", "base", "/river", "--river")
    text = resume(river, 35)
    assert "2 bridge repair huts" in text and "24 low bridge cells" in text
    run("--load-save", river, "--battlefield", game / "moved.map", code=2)
    sample = new(None, "scenario", "/training", "--example", "training")
    run("--load-save", sample, "--river", code=2)
    (game / "training.map").write_text("not the built-in sample", encoding="ascii")
    resume(sample, 35, "--game-dir", game)
    run("--load-save", sample, "--example", "outpost", code=2)
    run("--load-save", sample, "--scenario", game / "training.map", code=2)
    alias = game / "渡口 一.campaign"
    (game / "missions.campaign").rename(alias)
    campaign = new("山坡 一队", "campaign", alias.name, "--campaign", alias)
    assert "campaign 1 MISSION.MAP, frame 35" in resume(campaign, 35, "--game-dir", game)
    run("--load-save", campaign, "--self-test", code=2)
    run("--load-save", campaign, "--host", code=2)
    run("--load-save", campaign, "--credits", "5000", code=2)
    mission = game / "任务 三.map"
    run("--export-scenario", mission)
    scenario = new(None, "scenario", mission.name, "--scenario", mission)
    resume(scenario, 35, "--game-dir", game)
    moved_alias = alias.rename(game / "New name.CAMPAIGN")
    moved_mission = mission.rename(root / "异地 任务.MAP")
    resume(campaign, 35, "--campaign", moved_alias)
    resume(scenario, 35, "--scenario", moved_mission)
    run("--load-save", campaign, "--scenario", moved_mission, "--self-test", code=2)
    run("--load-save", scenario, "--campaign", moved_alias, "--self-test", code=2)
    # The first exported chapter and the standalone example are the same
    # mission, even if the text files use different formatting.
    resume(scenario, 35, "--scenario", game / "1.map")
    run("--load-save", scenario, "--scenario", game / "2.map", "--self-test", code=2)
    naval = new("航行", "naval", "-", "--naval")
    resume(naval, 300)
    run("--load-save", naval, "--scenario", moved_mission, "--self-test", code=2)
    fleet = new("舰队", "base", "-", "--base-battle", "--naval-support", "--engine-sidebar")
    resume(fleet, 310)
    strait = new("渡海", "base", "-", "--base-battle", "--strait")
    resume(strait, 1130)
    run("--load-save", strait, "--battlefield", game / "training.map", code=2)
    moved = new("搬迁", "base", "-", "--base-battle", "--redeploy", "--destroy-all")
    resume(moved, 84)
    base = new(None, "base", "-", "--base-battle", "--difficulty", "hard", "--credits", "15000",
               "--fog", "--players", "4", "--side", "blue", "--engine-sidebar", "--shields")
    text = resume(base, 35)
    assert "3 skirmish AIs" in text and "base credits 15000, AI 0" in text
    army = new(None, "base", "-", "--base-battle", "--starting-units", "10", "--engineers", "--shroud",
               expected_start="starting seat 2, 1 yards, 5 vehicles, 5 infantry,")
    with ZipFile(saves / f"{army}.zip") as archive:
        assert json.loads(archive.getinfo("turn.sav").comment)["rules"]["starting_units"] == 10
    resume(army, 35)
    run("--load-save", army, "--self-test", "--starting-units", "0", code=2)
    allied = new(None, "base", "-", "--base-battle", "--build-off-ally", "--players", "3",
                 "--teams", "4", "4", "0")
    with ZipFile(saves / f"{allied}.zip") as archive:
        rules = json.loads(archive.getinfo("turn.sav").comment)["rules"]
        assert rules["build_off_ally"] is True and rules["teams"] == [4, 4, 0]
    assert "restored teams 4 4 0" in resume(allied, 35)
    run("--load-save", allied, "--self-test", "--build-off-ally", code=2)
    field = game / "Ridge 2.yrm"
    field.write_bytes(four_corners())
    external = new("地面部队", "base", field.name, "--base-battle", "--battlefield", field,
                   "--starts", "4", "1", "3", "--players", "3", "--teams", "1", "0", "1",
                   "--ai-levels", "easy", "hard")
    # A named save uses a separate .slots directory, unlike the F6 archive.
    base_id, _, slot = external.partition(":")
    assert bytes.fromhex(slot).decode("utf-8") == "地面部队"
    with ZipFile(saves / f"{base_id}.slots" / f"{slot}.zip") as archive:
        assert json.loads(archive.getinfo("turn.sav").comment)["rules"]["ai_levels"] == ["easy", "hard"]
    text = resume(external, 35, "--game-dir", game)
    assert "restored teams 1 0 1" in text
    for seat, factors in ((2, "level 2, firepower 0.85, build time 1.20"),
                          (3, "level 0, firepower 1.10, build time 0.90")):
        assert f"starting AI seat {seat}, {factors}, credits 20000" in text, text[:1200]
        assert f"restored AI seat {seat}, {factors}" in text, text[:1200]
    run("--load-save", external, "--ai-levels", "easy", "hard", code=2)
    moved = root / "renamed.yrm"
    field.rename(moved)
    resume(external, 35, "--battlefield", moved)
    field.write_bytes(plateau())
    run("--load-save", external, "--self-test", "--game-dir", game, code=2)

    personal = saves.parent / "maps" / "Field-2P-123.map"
    personal.parent.mkdir()
    local = moved_mission.rename(personal.parent / "自制关卡.MAP")
    local_slot = new("自制地图", "scenario", local.name, "--game-dir", personal.parent.relative_to(root),
                     "--scenario", local.name)
    resume(local_slot, 35, "--game-dir", game)
    run("--export-map", personal, "--seed", "123")
    user_save = new(None, "base", personal.name, "--base-battle", "--battlefield", personal)
    with ZipFile(saves / f"{user_save}.zip") as archive:
        comment = json.loads(archive.getinfo("turn.sav").comment)
        assert comment["user_map"] and str(root) not in str(comment)
    resume(user_save, 35, "--game-dir", game)
    relocated = root / "relocated.map"
    personal.rename(relocated)
    assert "use --battlefield" in run("--load-save", user_save, "--self-test", "--game-dir", game, code=2)
    resume(user_save, 35, "--battlefield", relocated)

    package = personal.parent / "Fields.mmx"
    package.write_bytes(make_archive({"FIELDS.PKT": b"[MultiMaps]\r\n1=First\r\n2=Other\r\n",
                                      "FIRST.MAP": plateau(), "OTHER.MAP": relocated.read_bytes()}))
    chosen = new("包内地图", "base", "Fields.mmx:OTHER.MAP", "--base-battle",
                 "--battlefield", f"{package}:OTHER.MAP")
    resume(chosen, 35, "--game-dir", game)
    moved_package = package.rename(root / "移动后的地图包.mmx")
    resume(chosen, 35, "--battlefield", f"{moved_package}:OTHER.MAP")
    run("--load-save", chosen, "--battlefield", f"{moved_package}:FIRST.MAP", "--self-test", code=2)

    for reference in ("field.map", "包.mmx", "包.YRO:ONE.MAP", "maps.mix:local.mix:next.yrm",
                      "包.zip", "包.zip:草地.mpr", "包.zip:丘陵.yrm", "包.ZIP:岛.map",
                      "包.zip:Fields.MMX", "包.zip:Fields.MMX:OTHER.MAP", "包.zip:P.yro:A.YRM"):
        outer, leaf = split_reference("other folder/maps/" + reference)
        assert outer.parent == Path("other folder/maps") and leaf == reference and valid_map_name(leaf)
    for bad in ("", "A.zip:", "A.zip::x.map", "A.zip:sub/a.yrm", "A.zip:sub\\a.mpr",
                "A.zip:X.mmx:../x.map", "A.zip:X.yro:", "A.zip:X.mix", "A.zip:b.zip",
                "A.zip:a.map:b.map", "A.zip:X.yro:b.mmx", "A.zip:X.mmx:b.yro:c.map"):
        assert not valid_map_name(bad), bad
    # Keep the complete selection in the save, including when the ZIP lives
    # in the user's maps directory and the game is launched from elsewhere.
    bundle = personal.parent / "地图 合集.zip"
    with ZipFile(bundle, "w", compression=ZIP_DEFLATED) as archive:
        archive.writestr("Folder/Fields.mmx", moved_package.read_bytes())
        archive.writestr("平原/另一张.yrm", relocated.read_bytes())
    member = ":Fields.mmx:OTHER.MAP"
    zipped = new("压缩包", "base", bundle.name + member, "--base-battle", "--battlefield", str(bundle) + member)
    resume(zipped, 35, "--game-dir", game)
    moved_zip = bundle.rename(root / "新文件名.ZIP")
    resume(zipped, 35, "--battlefield", str(moved_zip) + member)
    resume(zipped, 35, "--battlefield", f"{moved_zip}:另一张.yrm")
    run("--load-save", zipped, "--battlefield", f"{moved_zip}:Fields.mmx:FIRST.MAP", "--self-test", code=2)

    # Existing saves without a menu description are still valid for --resume or F8.
    path = saves / f"{base}.zip"
    with ZipFile(path) as archive:
        turn = archive.read("turn.sav")
        info = archive.getinfo("turn.sav")
        settings = json.loads(info.comment)
        assert "ai_levels" not in settings["rules"]
        assert "starting_units" not in settings["rules"]
        assert "build_off_ally" not in settings["rules"]
        assert archive.comment.decode() == base and str(root) not in str(settings)
    for comment in (b"", b"{}", b"corrupt", json.dumps(dict(settings, source="unknown")).encode()):
        with ZipFile(path, "w") as archive:
            archive.comment = base.encode()
            info.comment = comment
            archive.writestr(info, turn)
        assert base not in run("--list-saves") and external in run("--list-saves")
        run("--load-save", base, "--self-test", code=2)
        if not comment:
            # Explicit zero must find the same F6 slot as the old command.
            legacy = run("--base-battle", "--difficulty", "hard", "--credits", "15000", "--players", "4",
                         "--shields", "--fog", "--starting-units", "0", "--self-test",
                         "--ai-levels", "default", "default", "default",
                         RA2_TEST_TRIAL_STORE="read", RA2_CONFIG_READONLY="1")
            assert "disk test read OK" in legacy
    print("Menu saves, named slots, map selection, custom campaigns, unsupported and legacy descriptions OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 save list ") as tmp:
        check(Path(sys.argv[1]).resolve(strict=True), Path(tmp))
