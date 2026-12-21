# SPDX-License-Identifier: GPL-3.0-or-later
"""Synthesize short cues for the generated trials, in the engine's native sound bank."""
from math import sin, tau
from struct import pack
from random import Random
import wave

from startup_test import archive

RATE = 22050


def tone(start, end, milliseconds, level=8500):
    """A pitch sweep with a short attack, decay and two quieter harmonics."""
    count = RATE * milliseconds // 1000
    pcm = bytearray()
    for i in range(count):
        t = i / count
        phase = tau * i / RATE * (start + .5 * t * (end - start))
        env = min(i / 70, 1) * (1 - t) ** 2
        sample = sin(phase) + .18 * sin(2 * phase) + .08 * sin(3 * phase)
        pcm += pack("<h", round(level * env * sample))
    return pcm


def explosion():
    """A short noise burst over a falling low tone."""
    noise = Random(947)
    count = RATE * 2 // 5
    pcm = bytearray()
    rumble = 0
    for i in range(count):
        t = i / count
        burst = noise.uniform(-1, 1)
        rumble = .8 * rumble + .2 * burst
        phase = tau * i / RATE * (130 - t * 51)
        env = min(i / 26, 1) * (1 - t) ** 2
        sample = .50 * sin(phase) + rumble + .48 * burst * (1 - t) ** 6
        pcm += pack("<h", round(11300 * env * sample))
    return pcm


def sound_bank(root):
    cues = {
        "Click": tone(1280, 610, 45, 5100),
        "Signal": tone(690, 800, 60) + tone(1030, 1030, 87),
        "Move": tone(475, 690, 140),
        "Target": tone(450, 380, 68) + tone(450, 280, 103),
        "Gather": tone(430, 540, 90) + tone(540, 660, 124),
        "Deny": tone(214, 121, 180),
        "Pulse": tone(870, 108, 176, 7200),
        "Break": explosion(),
        "Down": tone(370, 290, 80) + tone(275, 102, 218),
        "Construct": tone(82, 160, 114, 10300) + tone(140, 276, 164, 10700),
        "Ready": tone(660, 660, 88) + tone(990, 990, 174),
    }
    idx = bytearray(pack("<4sII", b"GABA", 2, len(cues)))
    bag = bytearray()
    ini = ["[Defaults]", "Volume=100", "Limit=3", "[SoundList]"]
    for index, (name, pcm) in enumerate(cues.items()):
        # Uncompressed, 16-bit little-endian, one channel.
        idx += pack("<16s5I", name.encode("ascii"), len(bag), len(pcm), RATE, 6, 0)
        bag += pcm
        ini.append(f"{index}={name}")
    for name in cues:
        ini.extend((f"[{name}]", f"Sounds={name}"))
    (root / "SOUNDMD.INI").write_bytes(("\r\n".join(ini) + "\r\n").encode("ascii"))
    (root / "AUDIOMD.MIX").write_bytes(archive({"AUDIO.IDX": idx, "AUDIO.BAG": bag}))
    announcements(root)


def announcements(root):
    """Short electronic cues for the engine's separate EVA voice channel."""
    cues = {
        "Building": tone(270, 318, 80) + tone(375, 460, 122),
        "Training": tone(585, 630, 112),
        "OnHold": tone(420, 420, 87) + tone(420, 420, 94),
        "Canceled": tone(510, 198, 155),
        "ConstructionComplete": tone(440, 440, 100) + tone(660, 660, 100) + tone(880, 880, 205),
        "UnitReady": tone(554, 554, 100) + tone(830, 830, 193),
        "OurBaseIsUnderAttack": (tone(588, 840, 142) + tone(720, 480, 133)) * 2,
        "OreMinerUnderAttack": (tone(323, 520, 128) + tone(566, 370, 104)) * 2,
        "InsufficientFunds": tone(415, 398, 100) + tone(311, 284, 133),
        "NewRallyPointEstablished": tone(805, 1054, 121),
        "Repairing": tone(215, 325, 80) + tone(325, 460, 155),
        "StructureSold": tone(850, 735, 101) + tone(670, 415, 145),
        "CannotDeployHere": tone(157, 128, 143),
        "LowPower": tone(145, 132, 176) + tone(147, 113, 225),
    }
    sections = ["[DialogList]"]
    for index, name in enumerate(cues):
        sections.append(f"{index}=EVA_{name}")
    for index, (name, samples) in enumerate(cues.items()):
        wav = f"NOTICE{index:02}"
        with wave.open(str(root / (wav + ".WAV")), "wb") as stream:
            stream.setparams((1, 2, RATE, 0, "NONE", "not compressed"))
            stream.writeframes(samples)
        sections.extend((f"[EVA_{name}]", f"Allied={wav}", f"Russian={wav}", f"Yuri={wav}"))
        if name.endswith("UnderAttack"):
            sections.append("Priority=IMPORTANT")
    (root / "EVAMD.INI").write_bytes(("\r\n".join(sections) + "\r\n").encode("ascii"))
