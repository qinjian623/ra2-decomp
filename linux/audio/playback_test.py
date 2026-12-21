#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Create a complete sound bank and streamed tracks from synthetic samples."""
from pathlib import Path
from struct import pack
import os
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "native"))
from startup_test import archive  # noqa: E402


def wave(rate, data, channels=2, bits=16):
    frame = channels * bits // 8
    fmt = pack("<HHIIHH", 1, channels, rate, rate * frame, frame, bits)
    return (b"RIFF" + pack("<I", len(data) + 36) + b"WAVEfmt " + pack("<I", len(fmt))
            + fmt + b"data" + pack("<I", len(data)) + data)


def metadata(wav):
    # JUNK is a legal RIFF chunk. Include a pad byte before the next header.
    extra = b"JUNK" + pack("<I", 5) + b"abcde\0"
    return b"RIFF" + pack("<I", len(wav) - 8 + len(extra)) + b"WAVE" + extra + wav[12:]


def ima_wave(value):
    # 505 mono samples per IMA block. A zero index and zero deltas preserve
    # the predictor so the postmix test can compare decoded levels exactly.
    fmt = pack("<HHIIHHHH", 17, 1, 11025, 11025 * 256 // 505, 256, 4, 2, 505)
    data = (pack("<hBB", value, 0, 0) + bytes(252)) * 44
    body = (b"WAVEfmt " + pack("<I", len(fmt)) + fmt + b"fact" + pack("<II", 4, 44 * 505)
            + b"data" + pack("<I", len(data)) + data)
    return b"RIFF" + pack("<I", len(body)) + body


def fixtures(root, library=False, loose_effect=False):
    # The 200 ms sound has to loop to survive the volume and focus changes.
    pcm = pack("<hh", 8192, -4096) * (22050 // 5)
    # IMA ADPCM at index zero with zero deltas keeps the initial predictor.
    ima = (pack("<hBB", 12288, 0, 0) + bytes(252)) * 32
    idx = (pack("<4sII", b"GABA", 2, 2)
           + pack("<16s5I", b"plain", 0, len(pcm), 22050, 7, 0)
           + pack("<16s5I", b"compressed", len(pcm), len(ima), 11025, 8, 256))
    sound = (b"[Defaults]\r\nVolume=100\r\n[SoundList]\r\n1=First\r\n2=Second\r\n"
             b"[First]\r\nSounds=$PLAIN\r\nControl=LOOP\r\n"
             b"[Second]\r\nSounds=#compressed\r\n")
    if library:
        sound = sound.replace(b"[First]", b"3=Broken\r\n[First]") + b"[Broken]\r\nSounds=unknown\r\n"
    if loose_effect:
        sound = sound.replace(b"[First]", b"4=LooseFX\r\n[First]") + b"[LooseFX]\r\nSounds=#LOOSE\r\n"
    stereo = (pack("<hh", -8192, 4096) * 22050 * 4
              + pack("<hh", 4096, 8192) * 22050 * 2)
    # Unsigned mono PCM uses 128 for silence and 192 for half amplitude.
    (root / "Loose.WAV").write_bytes(wave(11025, bytes([192]) * 22050, channels=1, bits=8))
    (root / "AudioMD.MIX").write_bytes(archive({
        "AUDIO.IDX": idx, "AUDIO.BAG": pcm + ima, "SOUNDMD.INI": sound,
        "TRACK.WAV": wave(22050, stereo),
    }))


def cache_effects(root):
    # Each WAV takes 64 cache pages. The 1 MiB cache can hold fewer than
    # 128 pages because every 8192-byte payload also needs an AudioFrame.
    frames = 512 * 1024 // 4
    (root / "HalfA.WAV").write_bytes(wave(22050, pack("<hh", -8192, 4096) * frames))
    (root / "HalfB.WAV").write_bytes(wave(22050, pack("<hh", 4096, 8192) * frames))
    large = pack("<hh", 4096, 4096) * (2 * frames + 1)
    short = pack("<hh", 8192, -4096) * (22050 // 5)
    idx = (pack("<4sII", b"GABA", 2, 2)
           + pack("<16s5I", b"large", 0, len(large), 22050, 7, 0)
           + pack("<16s5I", b"short", len(large), len(short), 22050, 7, 0))
    sound = (b"[Defaults]\r\nVolume=100\r\n[SoundList]\r\n"
             b"1=Oversized\r\n2=Both\r\n3=Shared\r\n4=PickOne\r\n5=ShortFX\r\n"
             b"6=Spaced\r\n7=Intro\r\n8=Outro\r\n9=HeldTail\r\n"
             b"[Spaced]\r\nSounds=HalfA HalfB\r\nControl=ALL\r\nDelay=50\r\n"
             b"[Intro]\r\nSounds=HalfA HalfB\r\nControl=ATTACK\r\n"
             b"[Outro]\r\nSounds=HalfA HalfB\r\nControl=DECAY\r\n"
             b"[HeldTail]\r\nSounds=HalfA HalfB\r\nControl=DECAY\r\nDelay=50\r\n"
             b"[Oversized]\r\nSounds=large\r\n"
             b"[Both]\r\nSounds=$HALFA #HALFB\r\nControl=ALL\r\n"
             b"[Shared]\r\nSounds=$HALFA #halfa\r\nControl=ALL\r\n"
             b"[PickOne]\r\nSounds=$HALFA #HALFB\r\nControl=RANDOM\r\n"
             b"[ShortFX]\r\nSounds=short\r\nControl=LOOP\r\n")
    (root / "AudioMD.MIX").write_bytes(archive({
        "AUDIO.IDX": idx, "AUDIO.BAG": large + short, "SOUNDMD.INI": sound,
    }))


def media(root):
    themes = (b"[Themes]\r\n1=FirstTrack\r\n2=NextTrack\r\n3=Missing\r\n4=Invalid\r\n"
              b"[FirstTrack]\r\nSound=$ThemeOne\r\nNormal=no\r\n"
              b"[NextTrack]\r\nSound=ThemeTwo\r\nNormal=yes\r\nName=TXT_NEXT\r\n"
              b"[Missing]\r\nSound=absent\r\n[Invalid]\r\nSound=bad\r\n")
    voices = (b"[DialogList]\r\n1=Signal\r\n2=Alt\r\n3=Missing\r\n"
              b"[Signal]\r\nAllied=allied\r\nRussian=russian\r\nYuri=absent\r\n"
              b"[Alt]\r\nYuri=yuri\r\n[Missing]\r\nAllied=bad\r\n")
    (root / "ThemeMD.MIX").write_bytes(archive({
        "THEMEMD.INI": themes, "BAD.WAV": wave(22050, bytes(256))[:-10],
        "THEMEONE.WAV": metadata(wave(44100, pack("<hh", -4096, 8192) * 88200)),
        "THEMETWO.WAV": wave(22050, pack("<hh", 4096, 4096) * 44100),
    }))
    (root / "LangMD.MIX").write_bytes(archive({
        "EVAMD.INI": voices,
        "ALLIED.WAV": wave(11025, bytes([192]) * 22050, channels=1, bits=8),
        "RUSSIAN.WAV": wave(11025, pack("<h", -8192) * 22050, channels=1),
        "YURI.WAV": metadata(ima_wave(12288)),
    }))


def classic_voices(root):
    # Base-game catalogs can have only the two original factions.
    (root / "Language.mix").write_bytes(archive({
        "EVA.INI": (b"[DialogList]\r\n1=ClassicEVA\r\n[ClassicEVA]\r\n"
                    b"Allied=alerta\r\nRussian=alertr\r\n"),
        "ALERTA.WAV": wave(11025, bytes([192]) * 22050, channels=1, bits=8),
        "ALERTR.WAV": wave(11025, pack("<h", -8192) * 22050, channels=1),
    }))


def classic_effects(root, loose=False):
    # Version 1 IDX records omit the final chunk-size field. The original
    # engine uses the same AUDIO.IDX and AUDIO.BAG names in both editions.
    pcm = pack("<hh", 8192, -4096) * (22050 // 5)
    bank = {
        "AUDIO.IDX": pack("<4sII16s4I", b"GABA", 1, 1, b"plain", 0, len(pcm), 22050, 7),
        "AUDIO.BAG": pcm,
        "SOUND.INI": (b"[Defaults]\r\nVolume=100\r\n[SoundList]\r\n1=ClassicFX\r\n"
                      b"[ClassicFX]\r\nSounds=$PLAIN\r\nControl=LOOP\r\n"),
    }
    if loose:
        for name, data in bank.items():
            (root / name.lower()).write_bytes(data)
    else:
        (root / "Audio.mix").write_bytes(archive(bank))
    return bank


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="ra2 audio ") as folder:
        root = Path(folder)
        exe = Path(sys.argv[1]).resolve(strict=True)
        env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_VIDEODRIVER="dummy",
                   RA2_CONFIG_READONLY="1", XDG_CONFIG_HOME=str(root / "config"))

        def run(*args, driver="dummy", directory=root):
            child = dict(env, SDL_AUDIO_DRIVER=driver, SDL_AUDIODRIVER=driver)
            subprocess.run([exe, *args], cwd=directory, env=child,
                           check=True, timeout=20)

        if sys.argv[2:] in (["dialog"], ["library"]):
            old = root / "classic"
            old.mkdir()
            if sys.argv[2] == "library":
                # Nothing at the root can enable audio. Both the samples
                # and their SOUND.INI live in the subdirectory archive.
                subdir = old / "MixFiles"
                subdir.mkdir()
                classic_effects(subdir)
                run("old-sound", directory=old)
                (subdir / "Audio.mix").unlink()
            classic_voices(old)
            if sys.argv[2] == "library":
                run("old-eva", directory=old)
            bank = classic_effects(old)
            if sys.argv[2] == "library":
                # Equal editions prefer the root. Its copy is audible.
                silent = {**bank, "AUDIO.BAG": bytes(len(bank["AUDIO.BAG"]))}
                (subdir / "Audio.mix").write_bytes(archive(silent))
            run("old-both", directory=old)
            if sys.argv[2] == "library":
                (subdir / "Audio.mix").unlink()
                # Both halves are valid, but they must come from the same
                # source. EVA stays playable even when ClassicFX is absent.
                for loose in ("AUDIO.IDX", "AUDIO.BAG"):
                    file = old / loose.lower()
                    file.write_bytes(bank[loose])
                    packed = {k: v for k, v in bank.items() if k != loose}
                    (old / "Audio.mix").write_bytes(archive(packed))
                    run("old-eva", directory=old)
                    file.unlink()
                    # Two different mounted archives also have separate banks.
                    other = old / "RA2MD.MIX"
                    other.write_bytes(archive({loose: bank[loose]}))
                    run("old-eva", directory=old)
                    other.unlink()
                # Reject bad headers even if all offsets and sizes fit.
                idx = bank["AUDIO.IDX"]
                for damaged in (b"oops" + idx[4:],
                                idx[:4] + pack("<I", 3) + idx[8:] + bytes(4)):
                    (old / "Audio.mix").write_bytes(archive({**bank, "AUDIO.IDX": damaged}))
                    run("old-eva", directory=old)
                (old / "Audio.mix").unlink()
                classic_effects(old, loose=True)
                # A present but empty MD catalog supersedes only its own type.
                (old / "EvaMD.ini").write_bytes(b"")
                run("old-sound", directory=old)
                (old / "SoundMD.ini").write_bytes(b"")
                run("bad-md", directory=old)

                # A classic effects catalog must enable audio by itself. Its
                # one stereo sample has exactly the same PCM as the old bank.
                loose = root / "standalone"
                loose.mkdir()
                (loose / "SOUND.INI").write_bytes(bank["SOUND.INI"])
                (loose / "PLAIN.WAV").write_bytes(metadata(wave(22050, bank["AUDIO.BAG"])))
                run("loose-fx", directory=loose)

                # SOUNDMD.INI is in AudioMD.MIX with two bank samples. Only
                # LooseFX and the deliberately truncated Broken use local WAVs.
                mixed = root / "mixed"
                mixed.mkdir()
                fixtures(mixed, library=True, loose_effect=True)
                (mixed / "Unknown.WAV").write_bytes(b"RIFF")
                run("mixed-fx", directory=mixed)
                (mixed / "Plain.wav").write_bytes(ima_wave(-8192))
                run("override-fx", directory=mixed)

                limited = root / "cache"
                limited.mkdir()
                cache_effects(limited)
                run("cache-fx", directory=limited)

        if sys.argv[2:] == ["dialog"]:
            run("silent")
            sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "font"))
            from font_test import strings
            (root / "local.csf").write_bytes(strings([(b"TXT_NEXT", "测试曲目", None)]))
            media(root)
            fixtures(root, library=True)
            run("full")
        elif sys.argv[2:] == ["library"]:
            run("silent")
            # The classic catalog alone must enable music, even without a
            # sound bank or EVA. Keep it present for the MD precedence test.
            (root / "Theme.ini").write_bytes(
                b"[Themes]\r\n1=Classic\r\n2=Empty\r\n3=Broken\r\n"
                b"[Classic]\r\nSound=$#Anthem\r\nNormal=no\r\n"
                b"[Empty]\r\nSound=#$$\r\n[Broken]\r\nSound=Cut\r\n")
            song = metadata(wave(11025, bytes([192]) * 22050, channels=1, bits=8))
            (root / "Anthem.WAV").write_bytes(song)
            (root / "Delta.WAV").write_bytes(ima_wave(8192))
            (root / "Cut.WAV").write_bytes(song[:-1])
            (root / "Unsupported.WAV").write_bytes(wave(22050, bytes(60), channels=1, bits=24))
            (root / "Short.WAV").write_bytes(b"RIFF")
            run("classic")
            (root / "ThemeMD.ini").write_bytes(b"")
            run("bad-md")
            (root / "ThemeMD.ini").unlink()
            media(root)
            # A second MD pack must not make the missing track playable.
            alternate = root / "MixFiles" / "ThemeMD.MIX"
            alternate.parent.mkdir()
            alternate.write_bytes(archive({"ABSENT.WAV": song}))
            run("streams")
            # Use the same INI and songs from the installation subdirectory.
            (root / "ThemeMD.MIX").replace(alternate)
            # A truncated index must not hide valid WAV tracks or voices.
            (root / "AudioMD.MIX").write_bytes(archive({
                "AUDIO.IDX": pack("<4sII", b"GABA", 2, 1), "AUDIO.BAG": bytes(2),
            }))
            run("streams")
            fixtures(root, library=True)
            # The MD pack in MixFiles takes priority over a complete
            # classic package at the root with different effects.
            (root / "AudioMD.MIX").rename(alternate.parent / "AudioMD.MIX")
            classic_effects(root)
            run("full")
            run("silent", driver="missing-driver")
        else:
            fixtures(root)
            run()
