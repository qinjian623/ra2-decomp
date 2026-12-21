#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Play generated Bink and VQA movies from editable missions and a campaign."""
import errno
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory
from unittest.mock import patch
from zipfile import ZipFile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "movie"))
from movie_test import sample  # noqa: E402
from vqa_test import clip  # noqa: E402
from mission_movies import MissionMovies  # noqa: E402
from screen_capture_test import inspect  # noqa: E402


def check_files(root, source, video):
    root.mkdir()
    art = root / "artmd.ini"
    original = b"[General]\r\nSample=43\r\n"
    art.write_bytes(original)
    movies = MissionMovies(root)
    movies.finish()
    assert art.read_bytes() == original
    (source.parent / "directory.bik").mkdir()
    (source.parent / "link.vqa").symlink_to(video)
    (source.parent / "broken.bik").write_bytes(video.read_bytes())
    for invalid in ("", "absent.bik", "directory.bik", "link.vqa", "LINK.Vqa", "broken.bik", "other.mp4",
                    str(video), "./" + video.name, "../" + video.name, "sub\\" + video.name):
        try:
            movies.add(source, "MISSION", "Intro", invalid)
        except ValueError as exc:
            assert "Basic/Intro" in str(exc)
        else:
            raise AssertionError(f"accepted movie {invalid!r}")
    assert list(root.iterdir()) == [art]
    # Preserve the exact cue for the same clip in both chapters, without
    # copying unrelated movie sections or saving the original filename.
    cue = '<Time=00:00:00:00, Duration=00:00:00:30, Position=23:Center, Color=255:0:0, Text="中A">'
    subtitle = source.parent / "SubtitleMD.TXT"
    classic = source.parent / "subtitle.txt"
    subtitle.write_bytes((f"\ufeffBeginMovie {video.stem}\n{cue}\nEndMovie\n"
                          f"BeginMovie OTHER\n{cue}\nEndMovie\n").encode("utf-16le"))
    classic.write_bytes((f"BeginMovie {video.stem}\n{cue.replace('中A', 'A')}\nEndMovie\n"
                         f"BeginMovie 撤退\n{cue}\nEndMovie\n").encode("utf-16le"))
    # The first copy crosses filesystems. Further chapters can link that copy.
    with patch("os.link", side_effect=OSError(errno.EXDEV, "cross-device link")):
        assert movies.add(source, "MISSION", "Intro", video.name) == "MISSIONI"
    first = root / "MISSIONI.VQA"
    assert first.read_bytes() == video.read_bytes() and not first.samefile(video)
    with patch("os.link", wraps=os.link) as link:
        assert movies.add(source, "PART02", "Win", video.name.swapcase()) == "PART02W"
        link.assert_called_once_with(first, root / "PART02W.VQA", follow_symlinks=False)
    movies.finish()
    prepared = (root / "subtitlemd.txt").read_bytes().decode("utf-16le")
    assert prepared == f"BeginMovie MISSIONI\r\n{cue}\r\nEndMovie\r\nBeginMovie PART02W\r\n{cue}\r\nEndMovie"
    assert movies.captions[source.parent]["撤退"] == (cue,)

    # An exact request must still win if a differently cased movie exists.
    first = source.parent / "Été.VqA"
    other = source.parent / "été.vqa"
    first.write_bytes(video.read_bytes())
    other.write_bytes(clip(count=3))
    movies.add(source, "CASE", "Intro", first.name)
    assert (root / "CASEI.VQA").read_bytes() == first.read_bytes()
    try:
        movies.add(source, "CASE", "Win", "ÉTÉ.VQA")
    except ValueError as exc:
        assert "Basic/Win" in str(exc) and "ambiguous filename" in str(exc)
    else:
        raise AssertionError("silently chose between two movies")
    # Only a genuinely absent Intro may be deferred when resuming. A
    # dangling symlink must fail even if the target no longer exists.
    (source.parent / "dangling.vqa").symlink_to("absent.vqa")
    missing = {}
    for field, invalid in (("Win", "absent.vqa"), ("Lose", "absent.vqa"), ("2", "absent.vqa"),
                           ("Intro", "ÉTÉ.VQA"), ("Intro", "../absent.vqa"), ("Intro", "link.vqa"),
                           ("Intro", "dangling.vqa"), ("Intro", "broken.bik"), ("Intro", "directory.bik")):
        try:
            movies.add(source, "RESUME", field, invalid, missing_intros=missing)
        except ValueError as exc:
            assert (("Movies/" if field.isdecimal() else "Basic/") + field) in str(exc)
        else:
            raise AssertionError(f"accepted {field}={invalid!r} while resuming")
    assert not missing
    assert not (root / "CASEW.VQA").exists()
    assert (root / "PART02W.VQA").read_bytes() == video.read_bytes()
    assert art.read_bytes() == original + b"\r\n[Movies]\r\n0=MISSIONI\r\n1=PART02W\r\n"


def check_movies(log, *expected):
    entries = re.findall(r"^ra2: mission movie (\w+) (\w+), (\d+) presentations$", log, re.MULTILINE)
    assert len(entries) == log.count("ra2: mission movie "), log[-1500:]
    assert [f"{kind} {name}" for kind, name, _ in entries] == list(expected), (entries, expected, log[-1500:])
    # Clearing the screen before and after a movie is not a decoded frame.
    assert all(int(count) > 2 for _, _, count in entries), entries


def transmissions(run, folder, source, original, intro, win, lose, ffmpeg, replay_without_movies, screens):
    # Short clips are also valid for a full-screen action. The wide clip
    # exercises downscaling and letterboxing on the 140x108 radar.
    intro.write_bytes(clip(count=12, width=128, height=96, quadrants=True, audio="pcm"))
    lose.write_bytes(clip(count=10, width=320, height=200, quadrants=True, palette=True, audio="pcm"))
    win.write_bytes(sample(width=320, height=192, levels=(135,) * 12) if ffmpeg else intro.read_bytes())
    source_text = original.replace("1,47,0,90", "1,47,0,1")

    def mission(*entries):
        actions = ",".join(f"{kind},0,{slot},0,0,0,0,A" for kind, slot in entries)
        return source_text.replace("1,56,0,10,0,0,0,0,A", f"{len(entries)},{actions}")

    def play(mode, *args, campaign=None):
        command = ("--self-test", "--campaign", campaign) if campaign else ("--self-test", "--scenario", source)
        opts = {"RA2_CONFIG_READONLY": "0", "RA2_TEST_SCREENSHOT": "movie-" + mode}
        return run(*command, "--language", "zh", *args, **opts)

    def panel(number, green):
        path = screens / f"SCRN{number:04d}.pcx"
        points = {(800-168+x, y): [] for y in (75, 118) for x in (52, 112)}
        inspect(path, 800, 600, samples=points)
        colors = sorted(points.values())
        if green is None:
            # Bink's generated Y plane is constant, with slight chroma variation.
            assert all(55 < min(rgb) <= max(rgb) < 215 and max(rgb)-min(rgb) <= 24 for rgb in colors), colors
        else:
            assert colors == [[0, 0, 248], [0, green, 0], [248, 0, 0], [248, green, 248]], colors

    # Reuse the same numbers in a different order in chapter two.
    # Trigger a full-screen action after queuing two voiced transmissions.
    # Only the playing clip can hold the single VQA audio channel.
    chapter = mission((100, 2), (117, 8), (10, 4)) + (
        f"\n[Movies]\n8={lose.name.upper()}\n4={intro.name}\n2={intro.name.upper()}\n")
    source.write_text(chapter, encoding="utf-8")
    other = source.with_name("后续.map")
    other.write_text(mission((10, 4), (117, 2)) + (
        f"\n[Movies]\n2={win.name}\n4={lose.name}\n"), encoding="utf-8")
    campaign = source.with_name("通讯.campaign")
    campaign.write_text(f"[Missions]\n1={source.name}\n2={other.name}\n", encoding="utf-8")
    tape = folder / "通讯.rec"
    log = play("show", "--record-file", tape, campaign=campaign)
    check_movies(log, "Trigger MISSION4", "Trigger PART024")
    assert "scenario CAMPAIGN COMPLETE" in log, log[-1300:]
    begins = re.findall(r"transmission began at frame (\d+), holds (\d+), messages (\d+)", log)
    ends = re.findall(r"transmission ended at frame (\d+), holds (\d+), updates (\d+)", log)
    assert len(begins) == len(ends) == 3, (begins, ends)
    for i, ((start, held, messages), (end, remaining, updates)) in enumerate(zip(begins, ends)):
        assert int(updates) >= 2 and remaining == "0", (begins, ends)
        if i:
            assert start == end and held == "1", (begins, ends)
        else:
            assert int(start) < int(end) and held == "0" and int(messages), (begins, ends)
    panel(0, 248)
    panel(1, 252)
    panel(2, None if ffmpeg else 248)
    replay_without_movies(("--campaign", campaign, "--self-test"), log, tape, chapters=2)

    standalone = mission((117, 2)) + f"\n[Movies]\n2={intro.name}\n"
    queued = mission((117, 2), (117, 2)) + f"\n[Movies]\n2={intro.name}\n"
    for i, control in enumerate(("pause", "skip", "save"), 3):
        # Escape and restore must discard queued transmissions too.
        source.write_text(standalone if control == "pause" else queued, encoding="utf-8")
        log = play(control)
        assert log.count("transmission began at frame") == log.count("transmission ended at frame") == 1, log[-1000:]
        assert "scenario MISSION COMPLETE" in log, log[-1000:]
        begin = re.search(r"began at frame (\d+), holds 1", log)
        end = re.search(r"ended at frame (\d+), holds 0, updates (\d+)", log)
        assert begin and end and begin[1] == end[1], log[-1000:]
        assert (int(end[2]) == 3 if control == "skip" else int(end[2]) >= 4), end.groups()
        if control == "pause":
            assert int(end[2]) > 10
        if control == "save":
            assert f"controls restored at frame {int(begin[1])+4}" in log
        panel(i, 248)

    for old, new, expected in (
            ("117,0,2", "117,0,3", "Actions/00000003 movie"),
            ("117,0,2", "117,1,2", "Actions/00000003 movie"),
            ("\n2=", "\n11=", "Movies/11"),
            (intro.name, "../" + intro.name, "Movies/2"),
            (intro.name, "absent.vqa", "Movies/2")):
        source.write_text(standalone.replace(old, new), encoding="utf-8")
        log = run("--self-test", "--scenario", source, status=2)
        assert expected in log, log[-1200:]

    # A second trigger fires while the radar is already showing a voiced clip.
    first = mission((100, 2)) + f"\n[Movies]\n2={intro.name}\n4={lose.name}\n"
    overlap = first.replace("00000004=1,36,0,10", "00000004=1,47,0,2").replace(
        "00000004=1,2,0,0,0,0,0,0,A", "00000004=1,10,0,4,0,0,0,0,A")
    source.write_text(overlap, encoding="utf-8")
    log = play("show")
    check_movies(log, "Trigger MISSION4")
    assert "scenario MISSION COMPLETE" in log, log[-1000:]
    assert log.count("transmission began at frame") == log.count("transmission ended at frame") == 1
    assert log.index("transmission began") < log.index("mission movie Trigger") < log.index("transmission ended"), log[-1200:]

    # Keep the voiced radar clip playing past the second trigger. Action 10
    # must survive the immediate victory (67) or defeat (68) that follows it.
    intro.write_bytes(clip(count=90, width=128, height=96, quadrants=True, audio="pcm"))
    ending = source.with_name("结局.vqa")
    ending.write_bytes(clip(count=6, width=320, height=200, audio="pcm"))
    # Avoid a competing outcome from combat in the exported mission.
    timed = overlap.replace("00000001=1,9,0,1", "00000001=1,47,0,90").replace(
        "00000002=1,10,0,0", "00000002=1,47,0,91")
    for action, field, result in ((67, "Win", "COMPLETE"), (68, "Lose", "FAILED")):
        final = timed.replace("[Basic]\n", f"[Basic]\n{field}={ending.name}\n").replace(
            "00000004=1,10,0,4,0,0,0,0,A", f"00000004=2,10,0,4,0,0,0,0,A,{action},0,0,0,0,0,0,A")
        source.write_text(final, encoding="utf-8")
        log = play("show")
        check_movies(log, "Trigger MISSION4", f"{field} MISSION{field[0]}")
        outcome = re.search(rf"scenario MISSION {result} at frame (\d+)", log)
        assert outcome and 2 * 15 <= int(outcome[1]) < 3 * 15, log[-1200:]
        begin = re.search(r"transmission began at frame (\d+), holds 0", log)
        end = re.search(r"transmission ended at frame (\d+), holds 0, updates (\d+)", log)
        assert begin and end and int(begin[1]) < 2 * 15 <= int(end[1]) and int(end[2]) >= 2, log[-1200:]
        assert begin.start() < log.index("mission movie Trigger") < end.start(), log[-1200:]
    print("Mission actions 10, 100, 117: voiced movies, pixels, holds, save and two-chapter replay OK")


def resume_campaign(run, root, original):
    # Save on chapter 2. A loading process must use the stage from the
    # engine's save, not the first map it initially builds in memory.
    manifest = root / "三个片头.campaign"
    manifest.write_text("[Missions]\n1=a.map\n2=b.map\n3=c.map\n", encoding="utf-8")
    openings = []
    for letter in "abc":
        intro = root / f"开场{letter}.vqa"
        intro.write_bytes(clip(count=4, width=320, height=200))
        openings.append(intro)
        mission = original.replace("[Basic]\n", f"[Basic]\nIntro={intro.name}\n")
        (root / f"{letter}.map").write_text(mission, encoding="utf-8")
    new = ("--campaign", manifest, "--self-test")
    saved = run(*new, "--language", "zh", RA2_TEST_TRIAL_STORE="campaign", RA2_CONFIG_READONLY="0")
    assert "scenario CAMPAIGN COMPLETE" in saved, saved[-1200:]
    check_movies(saved, "Intro MISSIONI", "Intro PART02I", "Intro PART02I", "Intro PART03I")
    identifier, = (line.split("\t")[-1] for line in run("--list-saves").splitlines()
                   if f"\tcampaign\t/F6\t{manifest.name}\t" in line)
    resume = ("--load-save", identifier, "--game-dir", root, "--language", "en", "--self-test")
    openings[0].unlink()
    openings[1].unlink()
    assert "Basic/Intro" in run(*new, status=2)
    loaded = run(*resume)
    assert "resumed save at frame 4, paused 1" in loaded, loaded[-1200:]
    assert loaded.count("missing Intro") == 2
    for number, intro in enumerate(openings[:2], 1):
        assert f"mission {number}: missing Intro ({intro.name})" in loaded
    check_movies(loaded)
    openings[2].unlink()
    failed = run(*resume, status=2)
    assert f"mission 3: Basic/Intro ({openings[2].name})" in failed, failed[-1200:]
    assert "resumed save" not in failed and "missing Intro" not in failed


def test(exe, folder, ffmpeg, *, triggered=False):
    env = {k: v for k, v in os.environ.items() if not k.startswith("RA2_TEST_")}
    env.update(SDL_VIDEO_DRIVER="dummy", SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               XDG_CONFIG_HOME=str(folder / "config"), XDG_DATA_HOME=str(folder / "data"),
               RA2_CONFIG_READONLY="1")

    def run(*args, status=0, **options):
        result = subprocess.run([exe, "--mission-test", *args], cwd=folder, env=dict(env, **options),
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=130,
                                text=True, errors="replace")
        log = result.stdout
        if result.returncode != status or any(t in log for t in ("Sanitizer", "runtime error:", "Traceback")):
            raise AssertionError((args, result.returncode, log[-1700:]))
        return log

    root = folder / "演习 1"
    root.mkdir()
    source = root / "试验场 一.map"
    run("--export-scenario", source)
    intro = root / "演习. 片段.VqA"
    win = root / ("演习. 片段.bIk" if ffmpeg else "胜利.vqa")
    lose = root / "撤退.vqa"
    intro.write_bytes(clip(width=320, height=200))
    win.write_bytes(sample() if ffmpeg else clip(width=320, height=200, packed=True))
    lose.write_bytes(clip(width=320, height=200, palette=True))
    check_files(folder / "staging", source, intro)

    def replay_without_movies(command, recorded, tape, chapters=1):
        files = (intro, win, lose, root / "SubtitleMD.TXT", root / "subtitle.txt")
        for video in files:
            (root / video.name).rename(folder / video.name)
        try:
            playback = run(*command, "--language", "en", "--replay-file", tape)
        finally:
            for video in files:
                (folder / video.name).rename(root / video.name)
        assert playback.count("ra2: playback finished") == chapters
        check_movies(playback)
        steps = [line for line in recorded.splitlines() if line.startswith("step ")]
        assert steps and steps == [line for line in playback.splitlines() if line.startswith("step ")]

    original = source.read_text(encoding="utf-8")
    settings = f"Intro={intro.name}\nWin={win.name}\nLose={lose.name}\n"
    content = original.replace("[Basic]\n", "[Basic]\n" + settings)
    source.write_text(content, encoding="utf-8")
    play = ("--scenario", source, "--self-test")
    replay = folder / "胜利.rec"
    capture = dict(RA2_CONFIG_READONLY="0", RA2_TEST_SCREENSHOT="outcome")
    screens = folder / "data" / "ra2-decomp" / "screenshots"
    if triggered:
        return transmissions(run, folder, source, original, intro, win, lose, ffmpeg, replay_without_movies, screens)
    victory = run(*play, "--language", "zh", "--record-file", replay, **capture)
    assert "scenario MISSION COMPLETE" in victory
    check_movies(victory, "Intro MISSIONI", "Win MISSIONW")
    # Verify the restored battlefield as well as the sidebar. A black game
    # surface after the last movie would still pass the frame count checks.
    inspect(screens / "SCRN0000.pcx", 800, 600)
    replay_without_movies(play, victory, replay)
    source.write_text(content.replace(intro.name, "../" + intro.name), encoding="utf-8")
    assert "Basic/Intro" in run(*play, "--replay-file", replay, status=2)

    source.write_text(content.replace("1,47,0,90", "1,47,0,1"), encoding="utf-8")
    defeat = run(*play, "--language", "en", **capture)
    assert "scenario MISSION FAILED" in defeat
    check_movies(defeat, "Intro MISSIONI", "Lose MISSIONL")
    inspect(screens / "SCRN0001.pcx", 800, 600)

    source.write_text(content, encoding="utf-8")
    saved = run(*play, "--language", "zh", RA2_TEST_TRIAL_STORE="write", RA2_CONFIG_READONLY="0")
    assert "disk test write OK" in saved
    check_movies(saved, "Intro MISSIONI")
    identifier = run("--list-saves").strip().split("\t")[-1]
    archive = folder / "data" / "ra2-decomp" / "trials" / (identifier + ".zip")
    with ZipFile(archive) as saved_game:
        profile = saved_game.getinfo("turn.sav").comment
        data = saved_game.read("turn.sav")
    for blob in (data, profile, replay.read_bytes()):
        for text in (str(root), intro.name, win.name, lose.name):
            assert text.encode() not in blob and text.encode("utf-16le") not in blob

    root = root.rename(folder / "新 目录")
    source = root / source.name
    loaded = run("--load-save", identifier, "--game-dir", root, "--language", "en", "--self-test")
    assert "resumed save at frame 35, paused 1" in loaded
    check_movies(loaded)
    assert "missing Intro" not in loaded
    (root / intro.name).unlink()
    assert "Basic/Intro" in run("--scenario", source, "--self-test", status=2)
    skipped = run("--load-save", identifier, "--game-dir", root, "--self-test")
    assert f"mission 1: missing Intro ({intro.name})" in skipped
    assert "resumed save at frame 35, paused 1" in skipped
    check_movies(skipped)
    # The actual Play_Movie path uses the game surfaces, independently of
    # the standalone player. Exercise resizing for both VQA colour modes.
    (root / intro.name).write_bytes(clip(width=960, height=540, quadrants=True))
    (root / lose.name).write_bytes(clip(width=432, height=864, quadrants=True, palette=True))
    if ffmpeg:
        (root / win.name).write_bytes(sample(width=864, height=432))
    second = root / "第二关.map"
    second.write_text(content.replace(settings, f"Intro={lose.name}\nWin={intro.name}\n"), encoding="utf-8")
    campaign = root / "两关.campaign"
    campaign.write_text(f"[Missions]\n1={source.name}\n2={second.name}\n", encoding="utf-8")
    campaign_play = ("--campaign", campaign, "--self-test")
    campaign_replay = folder / "两关.rec"
    chapters = run(*campaign_play, "--language", "zh", "--record-file", campaign_replay)
    assert "scenario CAMPAIGN COMPLETE" in chapters
    check_movies(chapters, "Intro MISSIONI", "Win MISSIONW", "Intro PART02I", "Win PART02W")
    replay_without_movies(campaign_play, chapters, campaign_replay, chapters=2)
    second.write_text(content.replace(win.name, "link.vqa"), encoding="utf-8")
    invalid = run("--campaign", campaign, "--self-test", status=2)
    assert "mission 2" in invalid and "Basic/Win" in invalid
    assert source.read_text(encoding="utf-8") == content
    assert all((root / path.name).stat().st_nlink == 1 for path in (intro, win, lose))
    resume_campaign(run, root, original)
    print("mission movies: victory, failure, replay, relocated save and skipped openings OK")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 movies ") as tmp:
        test(Path(sys.argv[1]).resolve(), Path(tmp), sys.argv[2] == "1", triggered="--triggers" in sys.argv[3:])
