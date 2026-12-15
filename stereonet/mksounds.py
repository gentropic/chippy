# /// script
# requires-python = ">=3.10"
# ///
"""Mistereo's sounds, synthesized (stdlib only): out/sounds/<i>.wav in SOUNDS order (sn.js SOUNDS: keep them identical).
The helpers are Chip's (../chip/mksounds.py). Run:  uv run mksounds.py
"""
import math
import pathlib
import random
import struct
import wave

SOUNDS = ["pop", "whoosh", "tap", "squeak", "swish", "chime", "boing", "click", "snore", "tick", "whir"]
SR = 22050
OUT = pathlib.Path(__file__).parent / "out" / "sounds"
rnd = random.Random(11)


def n(sec):
    return int(sec * SR)


def noise(sec):
    return [rnd.uniform(-1, 1) for _ in range(n(sec))]


def env(x, attack=0.004, decay=0.2, shape=1.0):
    out = []
    for i, v in enumerate(x):
        t = i / SR
        a = min(1.0, t / attack) if attack > 0 else 1.0
        out.append(v * a * math.exp(-t / decay) ** shape)
    return out


def biquad(x, kind, f, q=0.7):
    w = 2 * math.pi * f / SR
    al, c = math.sin(w) / (2 * q), math.cos(w)
    if kind == "lp":
        b0, b1, b2 = (1 - c) / 2, 1 - c, (1 - c) / 2
    elif kind == "hp":
        b0, b1, b2 = (1 + c) / 2, -(1 + c), (1 + c) / 2
    else:  # band-pass
        b0, b1, b2 = al, 0.0, -al
    a0, a1, a2 = 1 + al, -2 * c, 1 - al
    y, x1, x2, y1, y2 = [], 0.0, 0.0, 0.0, 0.0
    for v in x:
        o = (b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0
        x2, x1, y2, y1 = x1, v, y1, o
        y.append(o)
    return y


def tone(sec, f, f1=None, vib=0.0, vibf=0.0):
    out, ph = [], 0.0
    for i in range(n(sec)):
        t = i / SR
        fr = (f if f1 is None else f + (f1 - f) * t / sec) * (1 + vib * math.sin(2 * math.pi * vibf * t))
        ph += 2 * math.pi * fr / SR
        out.append(math.sin(ph))
    return out


def mix(*parts):
    m = max(len(p) for p in parts)
    return [sum(p[i] for p in parts if i < len(p)) for i in range(m)]


def at(x, sec):
    return [0.0] * n(sec) + x


def gain(x, g):
    return [v * g for v in x]


def make(name):
    if name == "pop":
        return gain(env(tone(0.09, 320, 950), 0.002, 0.03), 0.8)
    if name == "whoosh":
        x = biquad(noise(0.45), "bp", 900, 0.8)
        return [v * math.sin(math.pi * i / len(x)) ** 2 * 1.6 for i, v in enumerate(x)]
    if name == "tap":       # the board's edge on the desk: a small hollow knock
        return mix(gain(env(tone(0.12, 420, 300), 0.001, 0.03), 0.7), gain(env(biquad(noise(0.05), "bp", 1100, 1.0), 0.001, 0.012), 1.0))
    if name == "squeak":    # grease pencil on acetate
        return gain(env(tone(0.32, 1450, 1700, vib=0.05, vibf=31), 0.01, 0.12), 0.35)
    if name == "swish":     # a cloth across the screen
        x = biquad(noise(0.5), "bp", 2600, 0.6)
        return [v * math.sin(math.pi * i / len(x)) ** 1.5 * 1.3 for i, v in enumerate(x)]
    if name == "chime":
        return mix(*(at(gain(env(tone(1.1, f), 0.002, 0.35), 0.3), d) for f, d in [(1320, 0), (1760, 0.09), (2640, 0.18)]))
    if name == "boing":
        return gain(env(tone(0.35, 180, 420, vib=0.06, vibf=18), 0.003, 0.15), 0.6)
    if name == "click":
        return gain(env(biquad(noise(0.03), "bp", 3200, 2.0), 0.0005, 0.006), 1.6)
    if name == "snore":
        x = biquad(noise(0.9), "lp", 300)
        return [v * math.sin(math.pi * i / len(x)) * (0.6 + 0.4 * math.sin(2 * math.pi * 28 * i / SR)) * 2.2 for i, v in enumerate(x)]
    if name == "tick":      # the net's detent as it turns
        return gain(env(biquad(noise(0.02), "bp", 4200, 3.0), 0.0003, 0.004), 1.4)
    if name == "whir":      # the net spinning
        x = biquad(noise(0.8), "bp", 700, 2.5)
        return [v * math.sin(math.pi * i / len(x)) * (0.7 + 0.3 * math.sin(2 * math.pi * 24 * i / SR)) * 1.4 for i, v in enumerate(x)]
    raise KeyError(name)


def write(path, x):
    peak = max(1e-9, max(abs(v) for v in x))
    k = min(1.0, 0.9 / peak)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(SR)
        w.writeframes(b"".join(struct.pack("<h", int(max(-1, min(1, v * k)) * 32767)) for v in x))


if __name__ == "__main__":
    OUT.mkdir(parents=True, exist_ok=True)
    for i, name in enumerate(SOUNDS):
        write(OUT / f"{i}.wav", make(name))
        print(i, name)
