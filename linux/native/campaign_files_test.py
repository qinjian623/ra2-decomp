#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the editable example through the actual menu commands and disk saves."""
from pathlib import Path
from tempfile import TemporaryDirectory
import json
import os
import re
import subprocess
import sys


def record(run, root, folder):
    def steps(log):
        return [row for row in log.splitlines() if row.startswith("step ")]

    for mode, args, expected in (("pair", ("--campaign",), 2),
                                 ("sample", ("--sample-campaign",), 3),
                                 ("custom", ("--campaign", "missions.campaign"), 3)):
        target = root / f"全程 {mode}.rec"
        difficulty = {"pair": "easy", "sample": "hard", "custom": "normal"}[mode]
        code = ("easy", "normal", "hard").index(difficulty)
        pair = f"mission difficulty {code} vs {2 - code}"
        result = run(*args, "--self-test", "--record-file", target, "--language", "zh",
                     "--difficulty", difficulty, expected="recorded ")
        assert result.count(pair) == expected, (mode, result[:600])
        contents = target.read_bytes()
        magic, header, binary = contents.split(b"\n", 2)
        data = json.loads(header)
        assert data["campaign"] == mode and len(data["chapters"]) == expected, data
        assert data["difficulty"] == difficulty, data
        assert sum(data["chapters"]) == data["bytes"] == len(binary)
        assert str(folder) not in str(data) and "missions.campaign" not in str(data)
        assert result.count("ra2: recorded ") == expected and len(steps(result)) > 50
        play = args if mode == "custom" else ()
        replay = run(*play, "--self-test", "--replay-file", target, "--language", "en", expected="playback finished")
        assert replay.count("ra2: playback finished") == expected
        assert replay.count(pair) == expected, (mode, replay[:600])
        assert steps(result) == steps(replay), mode
        assert target.read_bytes() == contents
        print(f"Campaign {mode} replay: {expected} chapters, {len(steps(result))} steps OK")

    # An exit during a chapter change must not discard earlier chapters,
    # publish a zero-length part, or enter a chapter that was never played.
    partial = root / "半程.rec"
    for stop, count in (("1/0", 0), ("2/0", 1), ("2/48", 2)):
        result = run(*play, "--self-test", "--record-file", partial, "--language", "zh", stop=stop)
        if not count:
            assert "no frames recorded" in result and not partial.exists()
            continue
        header = json.loads(partial.read_bytes().split(b"\n", 2)[1])
        assert len(header["chapters"]) == count and all(header["chapters"])
        replay = run(*play, "--self-test", "--replay-file", partial, "--language", "en")
        assert steps(result) == steps(replay)
        assert replay.count("ra2: playback finished") == count
        assert f"ra2: campaign {count + 1} " not in replay
        partial.unlink()
    run("--self-test", "--replay-file", target, status=2, expected="requires the original --campaign")
    last = folder / "3.map"
    original = last.read_bytes()
    last.write_bytes(original.replace(b"Credits=50", b"Credits=60"))
    run(*play, "--self-test", "--replay-file", target, status=2, expected="same battlefield")
    last.write_bytes(original)
    bad = root / "broken.rec"
    for invalid in ([len(binary), 0], [len(binary) - 1], [1.25], "bad", None):
        data["chapters"] = invalid
        bad.write_bytes(magic + b"\n" + json.dumps(data).encode("ascii") + b"\n" + binary)
        run(*play, "--self-test", "--replay-file", bad, status=2, expected="invalid replay chapters")
    bad.write_bytes(contents[:-1] + bytes([contents[-1] ^ 1]))
    run(*play, "--self-test", "--replay-file", bad, status=2, expected="damaged replay data")


def branches(run, root, folder):
    sys.dont_write_bytecode = True
    from campaign_files import read_list
    from trial_scenario import parse

    manifest = folder / "missions.campaign"
    settings = manifest.read_text(encoding="utf-8") + "4=4.map\n5=5.map\n\n[Branches]\n"
    args = ("--campaign", manifest.name, "--self-test")

    def branch(rows):
        manifest.write_text(settings + rows + "\n", encoding="utf-8")

    for invalid in ("0=3", "-1=3", "01=3", "1=03", "1=2", "1=1", "3=1", "2=0", "3=6",
                    "1=+4", "1=４", "5=1", "2=4.map", "2=", "2=4\n2=5"):
        branch(invalid)
        try:
            read_list(manifest)
        except ValueError:
            continue
        raise AssertionError(f"accepted invalid branch {invalid}")
    branch("1=3\n3=5")
    assert read_list(manifest)[-1] == {1: 3, 3: 5}
    branch("2=4")

    template = (folder / "1.map").read_bytes()
    guard = (folder / "2.map").read_bytes()
    set_one = "28,0,1,0,0,0,0,A"
    clear_one = "29,0,1,0,0,0,0,A"

    def chapter(number, event, *before_win):
        ini = parse(guard if number == 2 else template)
        ini["Basic"]["Name"] = f"Branch {number}"
        ini["Events"]["00000001"] = event
        actions = (*before_win, "28,0,12,0,0,0,0,A", "1,0,0,0,0,0,0,A")
        ini["Actions"]["00000001"] = f"{len(actions)}," + ",".join(actions)
        with (folder / f"{number}.map").open("w", encoding="utf-8") as output:
            ini.write(output, space_around_delimiters=False)

    # The decision made in chapter 1 must survive chapter 2, its F6 save
    # and its restart. Chapter 3 sets the same flag on the longer route.
    # Without a second branch, 4 must still lead to 5 with the flag set.
    chapter(2, "1,47,0,1")
    chapter(3, "2,47,0,1,28,0,1", set_one)
    for number in (4, 5):
        chapter(number, "2,47,0,1,27,0,1")

    def route(log):
        return [int(n) for n in re.findall(r"^ra2: campaign (\d+) \S+\.MAP, frame ", log, re.MULTILINE)]

    for path, actions in (((1, 2, 3, 4, 5), (set_one, clear_one)), ((1, 2, 4, 5), (set_one,))):
        chapter(1, "1,47,0,1", *actions)
        recording = root / f"路线 {len(path)}.rec"
        log = run(*args, "--language", "zh", "--record-file", recording, expected="scenario CAMPAIGN COMPLETE")
        assert route(log) == list(path), (path, route(log))
        header = json.loads(recording.read_bytes().split(b"\n", 2)[1])
        assert len(header["chapters"]) == len(path) and all(header["chapters"]), header
        replay = run(*args, "--language", "en", "--replay-file", recording, expected="playback finished")
        assert route(replay) == list(path) and replay.count("ra2: playback finished") == len(path), route(replay)
        steps = [row for row in log.splitlines() if row.startswith("step ")]
        assert steps and steps == [row for row in replay.splitlines() if row.startswith("step ")]
        print(f"Campaign branch {path}: {len(steps)} steps match in Chinese and English")

    saved = run(*args, "--language", "zh", operation="campaign", expected="scenario CAMPAIGN COMPLETE")
    assert route(saved) == [1, 2, 2, 4, 5], route(saved)
    resume = "campaign 2 PART02.MAP, frame 4, relay 1, credits 10000"
    loaded = run(*args, "--language", "en", operation="continue-chapter", expected=resume)
    assert route(loaded.split(resume, 1)[1]) == [4, 5] and "scenario CAMPAIGN COMPLETE" in loaded, route(loaded)

    # Only the destination changed. The previous replay and save no longer match.
    branch("2=5")
    run(*args, "--replay-file", recording, status=2, expected="same battlefield")
    run(*args, operation="missing", expected="disk test missing OK")
    branch("2=3")
    run(*args, status=2, expected="invalid branch 2=3")
    print("Campaign branch persistence, restart, F6 restore and invalid destinations OK")


def check(game, root):
    folder = root / "渡口 1"
    data = root / "local"
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               XDG_CONFIG_HOME=str(root / "settings"), XDG_DATA_HOME=str(data))
    for name in ("RA2_TEST_TRIAL_STORE", "RA2_TEST_SLOT", "RA2_TEST_REPLAY_EXIT", "RA2_TEST_RECORD_STOP"):
        env.pop(name, None)

    def run(*args, cwd=folder, expected="", status=0, operation=None, named=False, stop=None):
        child = dict(env, RA2_CONFIG_READONLY="0" if operation == "campaign" else "1")
        if stop:
            child["RA2_TEST_RECORD_STOP"] = stop
        if operation:
            child["RA2_TEST_TRIAL_STORE"] = operation
        if named:
            child["RA2_TEST_SLOT"] = "守卫 2"
        proc = subprocess.run([game, "--game-dir", cwd, "--mission-test", *args], cwd=root, env=child,
                              text=True, errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                              timeout=235)
        text = proc.stdout
        if (proc.returncode != status or expected not in text or
                any(t in text for t in ("runtime error:", "Sanitizer", "Traceback"))):
            raise AssertionError((args, expected, proc.returncode, text[-1800:]))
        return text

    run("--export-campaign", folder.name, cwd=root, expected="wrote example campaign")
    files = {p.name: p.read_bytes() for p in folder.iterdir()}
    assert set(files) == {"1.map", "2.map", "3.map", "missions.campaign"}
    if sys.argv[2:] == ["--branches"]:
        return branches(run, root, folder)
    if sys.argv[2:] == ["--record"]:
        return record(run, root, folder)
    run("--export-campaign", folder.name, cwd=root, status=2)
    assert files == {p.name: p.read_bytes() for p in folder.iterdir()}
    manifest = folder / "missions.campaign"
    play = ("--campaign", manifest.name, "--self-test")
    # Saving in mission 2 and restarting it must not duplicate the funding.
    saved = run(*play, "--language", "zh", "--difficulty", "hard",
                operation="campaign", expected="scenario CAMPAIGN COMPLETE")
    assert saved.count("mission difficulty 2 vs 0") >= 4, saved[:650]
    assert saved.count("scenario ENTER NEXT MISSION") == 2 and "reached mission 3 of 3" in saved
    assert saved.count("campaign 2 PART02.MAP, frame 0, relay 1, credits 10000") == 2, saved
    assert "campaign 3 PART03.MAP, frame 0, relay 1, credits 7000" in saved
    for name in ("MISSION", "PART02", "PART03"):
        assert f"briefing {name}.MAP [OK]" in saved
    print(saved, end="", flush=True)
    # The built-in copy and the exported one have the same map data. The
    # alias, language and all of the source filenames are allowed to change.
    resume = "campaign 2 PART02.MAP, frame 4, relay 1, credits 10000"
    loaded = run("--sample-campaign", "--language", "en", "--self-test", "--difficulty", "easy",
                 operation="continue-chapter", expected=resume)
    assert "reached mission 3 of 3" in loaded and "scenario CAMPAIGN COMPLETE" in loaded
    assert loaded.count("mission difficulty 2 vs 0") >= 2, loaded[:800]
    moved = folder / "第二关 Été.MAP"
    (folder / "2.map").rename(moved)
    original = manifest.read_text().replace("2.map", "第二关 ÉTÉ.map")
    manifest.write_text(original)
    run(*play, "--language", "en", operation="chapter", expected=resume)
    other = folder / "第二关 été.Map"
    other.write_bytes(b"Not a campaign")
    run(*play, status=2, expected="mission 2: ambiguous filename")
    manifest.write_text(original.replace("第二关 ÉTÉ.map", moved.name))
    run(*play, "--language", "en", operation="chapter", expected=resume)
    other.unlink()
    alias = folder / "Redirect.Map"
    alias.symlink_to(moved)
    manifest.write_text(original.replace("第二关 ÉTÉ.map", "redirect.map"))
    run(*play, status=2, expected="mission 2 must name")
    alias.unlink()
    manifest.write_text(original)
    run(*play, "--language", "en", operation="campaign", named=True, expected="reached mission 3 of 3")
    run(*play, "--language", "zh", operation="chapter", named=True, expected=resume)
    # A rules or map change in a later chapter must select a different slot.
    last = folder / "3.map"
    last.write_bytes(files["3.map"].replace(b"Credits=50\n", b"Credits=60\n", 1))
    run(*play, operation="missing", expected="disk test missing OK")
    last.write_bytes(files["3.map"])
    run(*play, "--base-battle", status=2, expected="cannot be combined")
    run("--export-campaign", "unused", "--self-test", status=2, expected="only writes")
    run("--campaign", "absent.campaign", status=2, expected="not found")
    for bad, reason in (("3.map", "missing.map"), ("3.map", "../3.map"), ("3.map", "3.ini"),
                        ("3=3.map", "5=3.map"), ("CarryOverMoney=0.5", "CarryOverMoney=1.5")):
        manifest.write_text(original.replace(bad, reason))
        run(*play, status=2)
    # Verify the last map before attempting to play the first one.
    manifest.write_text(original)
    last.write_text("[Basic]\nName=Invalid\n")
    run(*play, status=2, expected="mission 3")
    last.write_bytes(files["3.map"])
    manifest.write_text(original.replace("3=3.map", "").replace("CarryOverCap=2000", "CarryOverCap=400"))
    final = run(*play, "--language", "en", expected="reached mission 2 of 2")
    assert "credits 8400" in final and "scenario CAMPAIGN COMPLETE" in final
    print("Three missions, progress, restart, two save types, relocation and changed campaign OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 campaign ") as directory:
        check(Path(sys.argv[1]).resolve(strict=True), Path(directory))
