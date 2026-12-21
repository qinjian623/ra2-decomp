#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check Linux field audio with a generated stereo bank and a temporary profile."""
from pathlib import Path
from struct import pack
from tempfile import TemporaryDirectory
import os
import subprocess
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "audio"))
from playback_test import wave, archive


def fixtures(root, loose=False):
    def sample(left, right):
        return pack("<hh", left, right) * 11025

    sound = b"""[Defaults]
Volume=100
Range=50
[SoundList]
1=Click
2=Respond
3=Fire
4=Create
5=Broken
[Click]
Sounds=click
[Respond]
Sounds=respond
[Fire]
Sounds=fire
[Create]
Sounds=create
[Broken]
Sounds=none
"""
    rules = b"""[AudioVisual]
GUIBuildSound=Click
CreateInfantrySound=Create
[VehicleTypes]
1=Car
2=Collector
[Collector]
Harvester=yes
VoiceHarvest=Click
[InfantryTypes]
1=Foot
[Car]
Primary=Cannon
VoiceMove=Respond
VoiceAttack=Respond
[Foot]
VoiceSelect=Broken,Respond
[Cannon]
Report=Fire
[MapCar]
Primary=Cannon
VoiceMove=Fire
[MapFoot]
VoiceAttack=Click
"""
    voices = b"""[DialogList]
1=EVA_Building
2=EVA_ConstructionComplete
3=EVA_Training
4=EVA_UnitReady
5=EVA_Repairing
[EVA_UnitReady]
Allied=ready
[EVA_Repairing]
Allied=train
[EVA_Building]
Allied=build
[EVA_ConstructionComplete]
Allied=ready
[EVA_Training]
Allied=train
"""
    bag = b""
    idx = pack("<4sII", b"GABA", 2, 4)
    for name, level in [(b"click", 8192), (b"respond", 4096), (b"fire", 16384), (b"create", 12288)]:
        # The EVA queue can delay the ready message by half a second.
        data = sample(level, 0) * (3 if name == b"create" else 1)
        idx += pack("<16s5I", name, len(bag), len(data), 22050, 7, 0)
        bag += data
    bank = {"AUDIO.IDX": idx, "AUDIO.BAG": bag, "SOUNDMD.INI": sound.replace(b"\n", b"\r\n")}
    if loose:
        for name, data in bank.items():
            (root / name.lower()).write_bytes(data)
    else:
        (root / "AudioMD.MIX").write_bytes(archive(bank))
    (root / "LangMD.MIX").write_bytes(archive({
        "EVAMD.INI": voices.replace(b"\n", b"\r\n"),
        "BUILD.WAV": wave(22050, sample(0, 12288)),
        "READY.WAV": wave(22050, sample(0, 8192)),
        "TRAIN.WAV": wave(22050, sample(0, 4096)),
    }))
    (root / "RulesMD.ini").write_bytes(rules.replace(b"\n", b"\r\n"))
    (root / "RA2MD.ini").write_bytes(b"[Audio]\r\nSoundVolume=.5\r\nVoiceVolume=1\r\n")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 field audio ") as folder:
        directory = Path(folder)
        game = directory / "game"
        game.mkdir()

        def run(*args, driver="dummy"):
            before = {p.name: p.read_bytes() for p in game.iterdir()}
            env = dict(os.environ, SDL_AUDIO_DRIVER=driver, SDL_VIDEO_DRIVER="dummy",
                       SDL_RENDER_DRIVER="software", RA2_CONFIG_READONLY="1" if args else "0",
                       XDG_CONFIG_HOME=str(directory / "config"))
            subprocess.run([Path(sys.argv[1]).resolve(), *args], cwd=game, env=env,
                           check=True, timeout=20)
            assert before == {p.name: p.read_bytes() for p in game.iterdir()}

        run("silent")
        fixtures(game)
        run("silent", driver="missing-ra2-test-device")
        for filename, mode in (("AudioMD.MIX", "voice"), ("LangMD.MIX", "sound")):
            file = game / filename
            backup = directory / filename
            file.rename(backup)
            run(mode)
            backup.rename(file)
        game = directory / "loose"
        game.mkdir()
        fixtures(game, loose=True)
        (game / "LangMD.MIX").unlink()
        run("sound")
        assert not (directory / "config" / "ra2-decomp" / "registry").exists()
        game = directory / "game"
        run()
