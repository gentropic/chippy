# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow", "numpy"]
# ///
"""Chip: his Cycles rest frame next to a live shot (vglive.exe --chip --shot), over a light and a dark background, plus
colour stats per part (masks from the Cycles frame: the live geometry matches it pixel for pixel).

  uv run compare.py <live.bmp> <out.png>
"""
import json
import pathlib
import struct
import sys

import numpy as np
from PIL import Image

OUT = pathlib.Path(__file__).resolve().parent.parent / "out"


def rest_frame():
    d = json.loads((OUT / "frames.json").read_text(encoding="utf-8"))
    a = next(x for x in d["anims"] if x["name"] == "RestPose")
    return Image.open(OUT / "frames" / f"{d['frames'][a['frames'][0]]['key']}.png").convert("RGBA")


def read_bmp(path):
    raw = pathlib.Path(path).read_bytes()
    off, w, h = struct.unpack_from("<I", raw, 10)[0], *struct.unpack_from("<ii", raw, 18)
    return Image.frombuffer("RGBA", (w, abs(h)), raw[off:off + w * abs(h) * 4], "raw", "BGRA", 0, -1 if h > 0 else 1).copy()


def lin_of(im):
    a = np.asarray(im).astype(float) / 255
    c = a[..., :3]
    return np.where(c <= 0.04045, c / 12.92, ((c + 0.055) / 1.055) ** 2.4), a[..., 3], c


def masks(ref):
    _, al, c = lin_of(ref)
    solid = al > 0.99
    mx, mn = c.max(-1), c.min(-1)
    sat = (mx - mn) / np.maximum(mx, 1e-6)
    return {"grip": solid & (c[..., 2] > c[..., 0] + 0.15) & (c[..., 2] > 0.3),
            "steel": solid & (sat < 0.12) & (mx > 0.25) & (mx < 0.9),
            "white": solid & (mn > 0.85),
            "rock": solid & (sat >= 0.12) & ~((c[..., 2] > c[..., 0] + 0.15) & (c[..., 2] > 0.3))}


def stats(im, M):
    lin, _, _ = lin_of(im)
    lum = lin @ np.array([0.2126, 0.7152, 0.0722])
    return {k: [round(float(v), 3) for v in lin[m].mean(0)] + [[round(float(np.percentile(lum[m], q)), 3) for q in (10, 50, 90)]] for k, m in M.items() if m.any()}


def main():
    live, ref = read_bmp(sys.argv[1]), rest_frame()
    if ref.size != live.size:
        ref = ref.resize(live.size, Image.LANCZOS)
    M = masks(ref)
    print("cycles", stats(ref, M))
    print("live  ", stats(live, M))
    W, H = live.size
    sheet = Image.new("RGBA", (W * 2, H * 2))
    for row, bg in enumerate([(236, 236, 236, 255), (24, 26, 32, 255)]):
        for col, im in enumerate([ref, live]):
            t = Image.new("RGBA", (W, H), bg)
            t.alpha_composite(im)
            sheet.paste(t, (col * W, row * H))
    sheet.convert("RGB").save(sys.argv[2])


if __name__ == "__main__":
    main()
