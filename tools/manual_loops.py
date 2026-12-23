#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The music in the manual's pictures: four loops at 100 BPM (whole bars, 48 kHz stereo), drums, bass, chords and
a melody. python3 tools/manual_loops.py <dir> writes loop1.wav ... loop4.wav there."""
import sys
import wave

import numpy as np

SR, BPM = 48000, 100
BEAT = SR * 60 // BPM
rng = np.random.default_rng(1)


def tone(note, n, harm, decay):
    t = np.arange(n) / SR
    f = 440 * 2 ** ((note - 69) / 12)
    y = sum(a * np.sin(2 * np.pi * f * (k + 1) * t) for k, a in enumerate(harm))
    return y * np.exp(-t * decay) * np.minimum(1, t / 0.004) * np.minimum(1, (n / SR - t) / 0.02)


def put(buf, at, y):
    at = int(at * BEAT)
    y = y[:len(buf) - at]
    buf[at:at + len(y)] += y


def drums(b):
    def kick():
        t = np.arange(SR // 3) / SR
        return np.sin(2 * np.pi * (48 * t + 9 * (1 - np.exp(-t * 28)))) * np.exp(-t * 11)

    def noise(n, d):
        return rng.standard_normal(n) * np.exp(-np.arange(n) / SR * d)
    for bar in range(len(b) // (4 * BEAT)):
        for at in (0, 2.5, 3.75 if bar % 2 else 2.5):
            put(b, bar * 4 + at, 0.8 * kick())
        for at in (1, 3):
            put(b, bar * 4 + at, 0.28 * noise(SR // 5, 22))
        for i in range(8):
            put(b, bar * 4 + i / 2, (0.12 if i % 2 else 0.06) * noise(SR // 16, 90))


def bass(b):
    for bar, root in enumerate((33, 29)):
        for at, step, ln in ((0, 0, 1), (1.5, 0, .5), (2, 12, .5), (2.75, 7, .75), (3.5, 10, .5)):
            put(b, bar * 4 + at, 0.45 * tone(root + step, int(ln * BEAT), (1, .5, .25, .1), 3))


def chords(b):
    for bar, notes in enumerate(((57, 60, 64, 67), (53, 57, 60, 64), (55, 59, 62, 65), (52, 55, 59, 62))):
        for at, ln in ((0, 2.4), (2.5, 1.4)):
            for n in notes:
                put(b, bar * 4 + at, 0.13 * tone(n, int(ln * BEAT), (1, .3, .15), 1.3))


def melody(b):
    for at, n, ln in ((0, 76, 1), (1, 79, .5), (1.5, 81, 1.5), (3, 79, 1), (4.5, 76, .5), (5, 74, 1), (6, 72, 1.75)):
        put(b, at, 0.4 * tone(n, int(ln * BEAT), (1, .1, .2), 2.2))


for i, (make, bars) in enumerate(((drums, 1), (bass, 2), (chords, 4), (melody, 2))):
    y = np.zeros(bars * 4 * BEAT)
    make(y)
    y = np.clip(y, -0.95, 0.95)
    with wave.open(f"{sys.argv[1]}/loop{i + 1}.wav", "wb") as w:
        w.setnchannels(2)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes((np.stack([y, y], 1) * 32767).astype("<i2").tobytes())
