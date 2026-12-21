#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise local and fallback music, EVA and effects with generated audio and labels."""
from io import BytesIO
from math import sin, tau
import os
from pathlib import Path
from struct import pack
import subprocess
import sys
from tempfile import TemporaryDirectory
import wave

sys.dont_write_bytecode = True
from bootstrap_test import archive  # noqa: E402
from font_test import strings  # noqa: E402


def tone(seconds, period):
    # Each period divides the sample rate exactly. Reuse one sine cycle
    # so all tracks have an integral duration, including the loose file.
    rate = 22050
    assert rate % period == 0
    samples = (round(24000 * sin(tau * i / period)) for i in range(period))
    cycle = b"".join(pack("<hh", value, value) for value in samples)
    data = BytesIO()
    with wave.open(data, "wb") as stream:
        stream.setparams((2, 2, rate, 0, "NONE", ""))
        stream.writeframes(cycle * (seconds * rate // period))
    return data.getvalue()


def mono_wave(rate, width, samples):
    data = BytesIO()
    with wave.open(data, "wb") as stream:
        stream.setparams((1, width, rate, 0, "NONE", ""))
        stream.writeframes(samples)
    return data.getvalue()


def voice(level, frames=33075):
    # Constant mono PCM survives resampling and is distinct from the
    # synthetic sweeps. Leave time to suspend the first line mid-stream.
    return mono_wave(22050, 2, pack("<h", level) * frames)


def announcements(game, variant):
    if variant == "md":
        # The expansion catalog has precedence over a conflicting loose
        # classic file. Its one entry has a different index in the trial.
        (game / "LangMD.mix").write_bytes(archive({
            "EVAMD.INI": (b"[DialogList]\r\n0=EVA_ConstructionComplete\r\n"
                          b"[EVA_ConstructionComplete]\r\nAllied=BuilderA\r\n"
                          b"Russian=BuilderR\r\nYuri=BuilderY\r\n"),
            "BUILDERA.WAV": voice(16384),
            "BUILDERR.WAV": voice(-16384),
            "BUILDERY.WAV": voice(24576),
        }))
        (game / "Eva.ini").write_bytes(
            b"[DialogList]\r\n0=EVA_ConstructionComplete\r\n"
            b"[EVA_ConstructionComplete]\r\nAllied=BuilderY\r\n")
    elif variant == "base":
        (game / "Eva.ini").write_bytes(
            b"[DialogList]\r\n0=EVA_InsufficientFunds\r\n"
            b"[EVA_InsufficientFunds]\r\nAllied=FundA\r\nRussian=Missing\r\nYuri=Broken\r\n")
        (game / "FuNdA.WaV").write_bytes(voice(-24576))
        (game / "Broken.wav").write_bytes(voice(16384)[:-16])
    else:
        # A useful local voice must remain available with no playable music.
        (game / "Language.mix").write_bytes(archive({
            "EVA.INI": (b"[DialogList]\r\n0=EVA_InsufficientFunds\r\n"
                        b"[EVA_InsufficientFunds]\r\nRussian=FundR\r\n"),
            "FUNDR.WAV": voice(16384),
        }))


def effect_bank(samples, version=2, ima=None):
    idx = bytearray(pack("<4sII", b"GABA", version, len(samples)))
    bag = bytearray()
    for name, level in samples.items():
        if name == ima:
            # Each 256-byte mono IMA block produces 505 samples. Index
            # zero with zero deltas leaves the signed predictor unchanged.
            data = (pack("<hBB", level, 0, 0) + bytes(252)) * 9
            rate, flags, block = 11025, 8, 256
        else:
            data = pack("<h", level) * 8820
            rate, flags, block = 22050, 6, 0
        idx += pack("<16s4I", name.encode("ascii"), len(bag), len(data), rate, flags)
        if version == 2:
            idx += pack("<I", block)
        bag += data
    return {"AUDIO.IDX": bytes(idx), "AUDIO.BAG": bytes(bag)}


def sound_list(events):
    lines = ["[SoundList]", *(f"{i}={event}" for i, event in enumerate(events))]
    for event, sample in events.items():
        lines += [f"[{event}]", f"Sounds={sample}"]
    return ("\r\n".join(lines) + "\r\n").encode("ascii")


def effects(game, variant, loose="AUDIO.IDX"):
    if variant in ("fallback", "mixed"):
        # Missing Signal event, damaged Click index and truncated Deny WAV.
        # Construct must still use its loose file with a broken bank and no music.
        (game / "Sound.ini").write_bytes(sound_list(
            {"Click": "Tap", "Deny": "Reject", "Construct": "Rivet"}))
        (game / "Reject.wav").write_bytes(voice(-24576, 8820)[:-16])
        (game / "Rivet.wav").write_bytes(voice(-20480, 8820))
        bank = effect_bank({"Tap": 16384})
        if variant == "mixed":
            # Both pieces are valid. Combining a loose piece with the
            # other in the archive would replace the synthetic Click.
            (game / loose.lower()).write_bytes(bank.pop(loose))
        else:
            bank["AUDIO.IDX"] = bank["AUDIO.IDX"][:-1]
        (game / "Audio.mix").write_bytes(archive(bank))
        return

    # Use different decoded levels for all six events, including two
    # valid versions of Tap. The loose file must win over either bank.
    folder = game / "MixFiles"
    folder.mkdir(exist_ok=True)
    samples = {"Rivet": -20480, "Tap": -12288, "Buzz": -16384,
               "Reject": 20480, "Crash": 24576, "Done": -24576}
    if variant == "base":
        # Unsigned 8-bit PCM at 192 should decode to signed 16-bit +16384.
        (game / "TaP.WaV").write_bytes(mono_wave(11025, 1, bytes([192]) * 4410))
        # The first three use same-name events. Classic RULES.INI supplies
        # an alias for Construct. Classic IDX entries omit the chunk size.
        (game / "Rules.ini").write_bytes(b"[AudioVisual]\r\nConstruction=BuildIt\r\n")
        (game / "Sound.ini").write_bytes(sound_list({
            "Deny": "Reject", "BuildIt": "Rivet", "Click": "Tap", "Signal": "Buzz",
            "Break": "Crash", "Ready": "Done"}))
        # A song available only in the sound pack must remain playable.
        bank = effect_bank(samples, version=1)
        bank["NIGHT.WAV"] = tone(3, 75)
        (folder / "Audio.mix").write_bytes(archive(bank))
        return

    # The rules point to different events from the playable same-name ones.
    # Neither a stale classic catalog nor its same-named samples should leak in.
    decoys = dict.fromkeys(("Click", "Signal", "Deny", "Construct", "Break", "Ready"), "Other")
    (game / "TaP.WaV").write_bytes(voice(16384, 8820))
    (game / "Other.wav").write_bytes(voice(12288, 8820))
    (game / "Sound.ini").write_bytes(sound_list(decoys))
    (game / "Rules.ini").write_bytes(b"[AudioVisual]\r\nGenericClick=Click\r\n")
    (game / "SoundMD.ini").write_bytes(sound_list({
        **decoys, "UIReject": "#Reject", "BuildIt": "Rivet", "UITap": "$#Tap",
        "UIBeep": "$Buzz", "Wreck": "Crash", "Trained": "Done"}))
    (game / "RulesMD.ini").write_bytes(
        b"[AudioVisual]\r\nGenericClick=UITap\r\nGenericBeep=UIBeep\r\nScoldSound=UIReject\r\n"
        b"Construction=BuildIt\r\nBuildingDieSound=Wreck\r\nCreateUnitSound=Trained\r\n")
    # The MD pack in the subdirectory must beat the classic pack at the root.
    # A truncated standalone sample must not hide the bank's valid Reject.
    # The short song in this pack must not replace the three-second theme.
    (game / "Reject.wav").write_bytes(voice(-24576, 8820)[:-16])
    bank = effect_bank(samples, ima="Buzz")
    bank["WAVEONE.WAV"] = tone(1, 63)
    (folder / "AudioMD.mix").write_bytes(archive(bank))
    (game / "Audio.mix").write_bytes(archive(effect_bank(dict.fromkeys(samples, 12288))))


def fixtures(game, variant):
    md = variant == "md"
    name = "THEMEMD" if md else "THEME"
    entries = [
        ("Intro", "Sound=Prelude\nNormal=no"),
        ("Broken", "Sound=Short"),
        ("Missing", "Sound=Absent"),
    ]
    # A correct WAV header does not guarantee a complete sample payload.
    files = {"PRELUDE.WAV": tone(2, 63), "SHORT.WAV": tone(2, 75)[:-16]}
    expected = [(40, "First light"), (32, "Freight line")]
    if variant != "fallback":
        title = "海港晨雾" if md else "河岸晨雾"
        labels = strings([(b"SCORE:Harbor", title, None)])
        (game / ("RA2MD.CSF" if md else "RA2.CSF")).write_bytes(labels)
        entries.insert(0, ("Harbor", "Sound=$WaveOne\nName=SCORE:Harbor\nNormal=yes"))
        entries.insert(2, ("Lantern", "Sound=#Lantern"))
        entries.insert(0, ("Crossing", "Sound=$WaveOne\nSide=SideA\nScenario=2"))
        entries.append(("WrongSide", "Sound=Night\nSide=SideB"))
        entries.append(("Evening", "Sound=Night\nName=SCORE:Unknown"))
        files["WAVEONE.WAV"] = tone(3, 50)
        (game / "Lantern.WAV").write_bytes(tone(2, 63))
        expected = [(3, title), (2, "Lantern"), (3, "Evening")]
    if md:
        # Night is available only in the classic pack at the root. Its
        # shorter copy of WaveOne must lose to the MD pack in MixFiles.
        (game / "THEME.INI").write_bytes(b"[Themes]\r\n1=Older\r\n[Older]\r\nSound=WaveOne\r\n")
        classic = {"WAVEONE.WAV": tone(2, 50), "NIGHT.WAV": tone(3, 75)}
        (game / "THEME.MIX").write_bytes(archive(classic))
        (game / "RA2.CSF").write_bytes(strings([(b"SCORE:Harbor", "旧港", None)]))
    lines = ["[Themes]", *(f"{i}={key}" for i, (key, _) in enumerate(entries, 1))]
    lines.extend(f"[{key}]\n{body}" for key, body in entries)
    (game / f"{name}.INI").write_bytes(("\n".join(lines) + "\n").replace("\n", "\r\n").encode("ascii"))
    folder = game / "MixFiles"
    folder.mkdir()
    if variant == "fallback":
        # A second copy must not contribute extra songs when the root has
        # a valid archive, even if none of its songs are playable.
        (game / "THEME.MIX").write_bytes(archive(files))
        (folder / "Theme.mix").write_bytes(archive({"ABSENT.WAV": tone(2, 50)}))
    else:
        (folder / f"{name}.mix").write_bytes(archive(files))
    return [f"score-track {i} {seconds} {title}" for i, (seconds, title) in enumerate(expected, 1)]


def check(exe, variant, loose="AUDIO.IDX"):
    case = f"{variant} ({loose})" if variant == "mixed" else variant
    with TemporaryDirectory(prefix="ra2 score ") as folder:
        root = Path(folder)
        game = root / "游戏 音乐"
        game.mkdir()
        expected = []
        checks = [f"ra2: local effects playback OK ({variant})"]
        if variant != "mixed":
            expected = fixtures(game, variant)
            announcements(game, variant)
            checks += ["ra2: local score playback OK", f"ra2: local EVA playback OK ({variant})"]
        effects(game, variant, loose)
        if variant == "md":
            checks += ["ra2: cannot read effect Reject.WAV, trying sound bank", "ra2: 6 local sound effects"]

        def snapshot():
            return {p.relative_to(game): p.read_bytes() for p in game.rglob("*") if p.is_file()}

        before = snapshot()
        env = dict(os.environ, HOME=str(root), XDG_CONFIG_HOME=str(root / "config"),
                   XDG_DATA_HOME=str(root / "data"), SDL_VIDEO_DRIVER="dummy",
                   SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
                   RA2_LANGUAGE="en", RA2_TEST_SCORE="1", RA2_TEST_EVA=variant,
                   RA2_TEST_LOCAL_EFFECTS="1")
        script = Path(__file__).resolve().with_name("mission_test.py")
        run = subprocess.run([sys.executable, script, "--interactive", exe, "--game-dir", game,
                              "--production", "--self-test"], cwd=root, env=env, timeout=125,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8", errors="replace")
        lines = run.stdout.splitlines()
        actual = [line for line in lines if line.startswith("score-track ")]
        if (run.returncode or actual != expected or any(check not in lines for check in checks) or
                "Sanitizer" in run.stdout or "runtime error:" in run.stdout):
            raise AssertionError(f"{case}: exit {run.returncode}, expected {expected}, got {actual}\n"
                                 f"{run.stdout[-3000:]}")
        assert snapshot() == before, case
        print(f"{case}: {actual}, {', '.join(checks)}", flush=True)


if __name__ == "__main__":
    program = Path(sys.argv[1]).resolve(strict=True)
    for mode in ("md", "base", "fallback"):
        check(program, mode)
    for piece in ("AUDIO.IDX", "AUDIO.BAG"):
        check(program, "mixed", piece)
