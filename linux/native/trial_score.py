# SPDX-License-Identifier: GPL-3.0-or-later
"""Original, synthesized instrumental loops for the temporary Linux trials."""
from array import array
from functools import cache
from math import sin, tau
from pathlib import Path
from random import Random
from shutil import copyfile
import sys
import wave

RATE = 11025
TRACKS = ("TRIAL01.WAV", "TRIAL02.WAV")


def track(path, tempo, chords, melody):
    # Eight bars with a second, denser arrangement on the repeat.
    beat = round(RATE * 60 / tempo)
    step = beat // 2
    length = 16 * step * 8
    mix = [0] * length
    noise = Random(tempo)

    @cache
    def voice(note, steps, kind):
        # Notes are MIDI pitches. Keep the bass close to a sine wave and
        # brighten the higher parts with a couple of quiet overtones.
        w = tau * 440 * (2 ** ((note - 69) / 12)) / RATE
        n = step * steps
        if kind == "pad":
            return [round((sin(w*i) + .58*sin(w*i*1.005)) * 590 * min(i/900, 1, (n-i)/1800))
                    for i in range(n)]
        scale = 2640 if kind == "bass" else 2050
        return [round((sin(w*i) + .28*sin(2*w*i) + .12*sin(3*w*i)) *
                      scale * min(i/72, 1) * (1 - i/n)**2) for i in range(n)]

    def put(at, samples):
        begin = at * step
        for i, sample in enumerate(samples[:length-begin], begin):
            mix[i] += sample

    drum = [round(3600 * sin(tau * i / RATE * (132 - 53*i/step)) *
                  min(i/27, 1) * (1-i/step)**3) for i in range(step)]
    hat = [round(740 * noise.uniform(-1, 1) * (1-i/600)**3) for i in range(600)]
    rim = [round((noise.uniform(-.6, .6) + .4*sin(i*.19)) * 1740 *
                 (1-i/1550)**3) for i in range(1550)]

    for bar in range(16):
        at = bar * 8
        bass, *chord = chords[bar % 4]
        for pitch in chord:
            put(at, voice(pitch, 8, "pad"))
        for i in (0, 3, 6):
            put(at + i, voice(bass + (12 if i == 3 and bar >= 8 else 0), 2, "bass"))
        for i in (0, 4):
            put(at + i, drum)
        if bar % 8 > 1:
            for i in (1, 3, 5, 7):
                put(at + i, hat)
        if bar >= 8:
            for i in (2, 6):
                put(at + i, rim)
        for i, pitch in enumerate(melody[bar % 4]):
            if pitch:
                put(at + i, voice(pitch, 2 if bar < 8 else 3, "lead"))

    # A staggered echo widens the mix. Fade both ends to avoid a pop on repeat.
    stereo = array('h')
    left, right = step * 3//2, step * 5//2
    for i, x in enumerate(mix):
        gain = min(1., i / 2200, (length - i) / step)
        a = x + (0 if i < left else mix[i-left] * .19)
        b = x + (0 if i < right else mix[i-right] * .23)
        stereo.append(round(a * gain))
        stereo.append(round(b * gain))
    if sys.byteorder != "little":
        stereo.byteswap()
    with wave.open(str(path), 'wb') as output:
        output.setparams((2, 2, RATE, 0, 'NONE', ''))
        output.writeframes(stereo)


def trial_score(root, build=None):
    # Both tracks are deterministic. Render them once during the build so
    # opening several game windows doesn't resynthesize the same samples.
    if build is not None:
        cached = build / "trial-score"
        if all((cached / name).is_file() for name in TRACKS):
            for name in TRACKS:
                copyfile(cached / name, root / name)
            return
    track(root / TRACKS[0], 96,
          ((38, 53, 57, 64), (34, 53, 57, 62), (41, 53, 57, 60), (36, 52, 55, 62)),
          ((69, 0, 0, 72, 0, 65, 64, 0), (62, 0, 0, 0, 65, 0, 0, 69),
           (72, 0, 0, 69, 0, 67, 65, 0), (64, 0, 0, 0, 0, 62, 64, 0)))
    track(root / TRACKS[1], 120,
          ((33, 52, 57, 60), (40, 52, 55, 59), (38, 50, 54, 57), (43, 50, 55, 59)),
          ((0, 64, 69, 0, 72, 0, 69, 0), (0, 67, 0, 71, 0, 64, 0, 0),
           (0, 69, 74, 0, 78, 0, 74, 0), (71, 0, 0, 67, 0, 0, 62, 64)))


if __name__ == "__main__":
    target = Path(sys.argv[1])
    target.mkdir(parents=True, exist_ok=True)
    trial_score(target)
