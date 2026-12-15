# /// script
# requires-python = ">=3.10"
# ///
"""Chip's sounds, synthesized (stdlib only): out/sounds/<i>.wav in SOUNDS order.

The order is the sound index used by the Agent manifest (out/chip.txt) and by the page (index.html SOUNDS):
keep the two lists identical.
Run:  uv run mksounds.py
"""
import math
import pathlib
import random
import struct
import wave

SOUNDS = ["tink", "clack", "pop", "whoosh", "scribble", "beep", "chime", "thud", "crash", "snore", "rustle", "boing", "tap"]
SR = 22050
OUT = pathlib.Path(__file__).parent / "out" / "sounds"
rnd = random.Random(7)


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
    if name == "tink":      # hammer face on the screen glass
        return mix(*(gain(env(tone(0.45, f), 0.001, d), g) for f, g, d in [(2350, 0.5, 0.12), (3720, 0.25, 0.08), (5150, 0.12, 0.05)]))
    if name == "clack":     # pick on rock
        return gain(env(biquad(noise(0.09), "bp", 1900, 1.2), 0.001, 0.02), 2.2)
    if name == "pop":       # a prop appears
        return gain(env(tone(0.09, 320, 950), 0.002, 0.03), 0.8)
    if name == "whoosh":
        x = biquad(noise(0.45), "bp", 900, 0.8)
        return [v * math.sin(math.pi * i / len(x)) ** 2 * 1.6 for i, v in enumerate(x)]
    if name == "scribble":  # pick tip on paper
        x = biquad(noise(0.7), "hp", 2500)
        return [v * (0.5 + 0.5 * math.sin(2 * math.pi * 13 * i / SR)) ** 2 * 0.9 for i, v in enumerate(x)]
    if name == "beep":      # XRF analyser
        return gain([1 if v > 0 else -1 for v in tone(0.12, 1800)], 0.18)
    if name == "chime":
        return mix(*(at(gain(env(tone(1.1, f), 0.002, 0.35), 0.3), d) for f, d in [(1320, 0), (1760, 0.09), (2640, 0.18)]))
    if name == "thud":      # hammer face on the slab
        return mix(gain(env(tone(0.25, 110, 45), 0.002, 0.08), 0.9), gain(env(biquad(noise(0.1), "lp", 600), 0.001, 0.03), 0.8))
    if name == "crash":     # the knob shatters
        base = gain(env(biquad(noise(0.7), "bp", 1400, 0.6), 0.001, 0.15), 1.4)
        clicks = [at(gain(env(biquad(noise(0.05), "bp", rnd.uniform(1500, 3500), 2), 0.001, 0.015), 1.5), rnd.uniform(0.05, 0.5)) for _ in range(7)]
        return mix(base, *clicks)
    if name == "snore":
        x = biquad(noise(0.9), "lp", 300)
        return [v * math.sin(math.pi * i / len(x)) * (0.6 + 0.4 * math.sin(2 * math.pi * 28 * i / SR)) * 2.2 for i, v in enumerate(x)]
    if name == "rustle":    # notebook page / sample bag
        x = biquad(noise(0.3), "hp", 1800)
        return [v * math.sin(math.pi * i / len(x)) * (0.5 + 0.5 * rnd.random()) for i, v in enumerate(x)]
    if name == "boing":     # hop
        return gain(env(tone(0.35, 180, 420, vib=0.06, vibf=18), 0.003, 0.15), 0.6)
    if name == "tap":       # butt on rock, softer
        return gain(env(biquad(noise(0.05), "bp", 900, 1.0), 0.001, 0.012), 1.2)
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
