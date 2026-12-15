# /// script
# requires-python = ">=3.10"
# ///
"""Mr Variogram's sounds, synthesized (stdlib only): out/sounds/<i>.wav in SOUNDS order.

Keep SOUNDS identical to the page's (index.html SOUNDS): the index is the Agent manifest's sound number.
Run:  uv run mksounds.py
"""
import math
import pathlib
import random
import struct
import wave

SOUNDS = ["pop", "whoosh", "boing", "chime", "tink", "babble", "ding", "kaboom", "click", "tada", "swoosh", "boop"]
SR = 22050
OUT = pathlib.Path(__file__).parent / "out" / "sounds"
rnd = random.Random(11)


def n(sec):
    return int(sec * SR)


def tone(sec, f, f1=None, shape="sin"):
    out, ph = [], 0.0
    for i in range(n(sec)):
        fr = f if f1 is None else f + (f1 - f) * i / n(sec)
        ph += 2 * math.pi * fr / SR
        v = math.sin(ph)
        out.append(v if shape == "sin" else (1 if v > 0 else -1) if shape == "sq" else 2 / math.pi * math.asin(v))
    return out


def env(x, attack=0.004, decay=0.2):
    return [v * min(1.0, i / SR / attack) * math.exp(-i / SR / decay) for i, v in enumerate(x)]


def lowpass(x, f):
    a = 1 - math.exp(-2 * math.pi * f / SR)
    y, o = [], 0.0
    for v in x:
        o += a * (v - o)
        y.append(o)
    return y


def noise(sec):
    return [rnd.uniform(-1, 1) for _ in range(n(sec))]


def mix(*parts):
    m = max(len(p) for p in parts)
    return [sum(p[i] for p in parts if i < len(p)) for i in range(m)]


def at(x, sec):
    return [0.0] * n(sec) + x


def gain(x, g):
    return [v * g for v in x]


def make(name):
    if name == "pop":
        return gain(env(tone(0.09, 300, 1000), 0.002, 0.03), 0.8)
    if name == "whoosh":
        x = lowpass(noise(0.4), 1200)
        return [v * math.sin(math.pi * i / len(x)) ** 2 * 3 for i, v in enumerate(x)]
    if name == "boing":
        out, ph = [], 0.0
        for i in range(n(0.45)):
            t = i / SR
            ph += 2 * math.pi * (160 + 260 * t / 0.45) * (1 + 0.08 * math.sin(2 * math.pi * 16 * t)) / SR
            out.append(math.sin(ph) * math.exp(-t / 0.2))
        return gain(out, 0.7)
    if name == "chime":
        return mix(*(at(gain(env(tone(1.0, f), 0.002, 0.3), 0.28), d) for f, d in [(1046, 0), (1318, 0.08), (1568, 0.16), (2093, 0.24)]))
    if name == "tink":    # glove on the screen glass
        return mix(*(gain(env(tone(0.4, f), 0.001, d), g) for f, g, d in [(2100, 0.5, 0.1), (3300, 0.25, 0.07)]))
    if name == "babble":  # cartoon talking: formant-ish blips
        parts, t = [], 0.0
        while t < 1.4:
            d = rnd.uniform(0.06, 0.13)
            f0 = rnd.uniform(170, 260)
            syl = [math.sin(2 * math.pi * f0 * i / SR) * 0.6 + math.sin(2 * math.pi * f0 * 2.7 * i / SR) * 0.3 for i in range(n(d))]
            parts.append(at([v * math.sin(math.pi * i / len(syl)) for i, v in enumerate(syl)], t))
            t += d + rnd.uniform(0.01, 0.05)
        return gain(mix(*parts), 0.5)
    if name == "ding":
        return gain(env(tone(0.8, 1760), 0.001, 0.25), 0.4)
    if name == "kaboom":
        x = lowpass(noise(1.0), 500)
        return mix(gain(env(x, 0.002, 0.3), 2.2), gain(env(tone(0.5, 80, 35), 0.002, 0.2), 0.8))
    if name == "click":
        return gain(env(noise(0.02), 0.0005, 0.004), 0.9)
    if name == "tada":
        return mix(*(at(gain(env(tone(0.5, f, shape="tri"), 0.005, 0.35), 0.3), d) for f, d in [(523, 0), (659, 0.1), (784, 0.2), (1046, 0.32)]))
    if name == "swoosh":
        x = lowpass(noise(0.25), 3000)
        return [v * math.sin(math.pi * i / len(x)) * 1.6 for i, v in enumerate(x)]
    if name == "boop":
        return gain(env(tone(0.12, 520, 380), 0.003, 0.06), 0.6)
    raise KeyError(name)


def write(path, x):
    k = min(1.0, 0.9 / max(1e-9, max(abs(v) for v in x)))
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
