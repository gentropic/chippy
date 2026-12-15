# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow", "numpy"]
# ///
"""Side-by-side of the Cycles rest frame and a vglive shot, over a light and a dark background, plus colour stats
(mean linear RGB of the body, eye whites and dots) to tune the live look against.

  uv run compare.py <live.bmp> <out.png>
"""
import hashlib
import json
import pathlib
import sys

import numpy as np
from PIL import Image

HERE = pathlib.Path(__file__).resolve().parent
OUT = HERE.parent / "out"


def rest_frame():
    d = json.loads((OUT / "frames.json").read_text(encoding="utf-8"))
    a = next(x for x in d["anims"] if x["name"] == "RestPose")
    f = d["frames"][a["frames"][0]]
    key = hashlib.sha1(json.dumps(f, sort_keys=True).encode()).hexdigest()[:16]
    return Image.open(OUT / "frames" / f"{key}.png").convert("RGBA")


def lin_of(im):
    a = np.asarray(im).astype(float) / 255
    rgb = a[..., :3]
    return np.where(rgb <= 0.04045, rgb / 12.92, ((rgb + 0.055) / 1.055) ** 2.4), a[..., 3], rgb


def masks(ref):   # from the Cycles frame; the live geometry matches it pixel for pixel
    _, al, c = lin_of(ref)
    solid = al > 0.99
    return {"body": solid & (c[..., 0] > 0.45) & (c[..., 2] < 0.35), "white": solid & (c.min(-1) > 0.7),
            "dot": solid & (c[..., 2] > 0.5) & (c[..., 0] < 0.4)}


def stats(im, M):
    lin, _, _ = lin_of(im)
    return {k: [round(float(v), 3) for v in lin[m].mean(0)] for k, m in M.items()}


def spread(im, M):   # luminance percentiles inside each mask: how the shading is distributed, not just its mean
    lin, _, _ = lin_of(im)
    lum = lin @ np.array([0.2126, 0.7152, 0.0722])
    return {k: [round(float(np.percentile(lum[m], q)), 4) for q in (5, 25, 50, 75, 95)] for k, m in M.items()}


def read_bmp(path):   # Pillow drops a 32-bit BI_RGB bmp's 4th byte; vglive puts straight alpha there
    import struct
    raw = pathlib.Path(path).read_bytes()
    off, w, h = struct.unpack_from("<I", raw, 10)[0], *struct.unpack_from("<ii", raw, 18)
    return Image.frombuffer("RGBA", (w, abs(h)), raw[off:off + w * abs(h) * 4], "raw", "BGRA", 0, -1 if h > 0 else 1).copy()


def main():
    live = read_bmp(sys.argv[1])
    ref = rest_frame()
    if ref.size != live.size:
        ref = ref.resize(live.size, Image.LANCZOS)
    M = masks(ref)
    print("cycles", stats(ref, M))
    print("live  ", stats(live, M))
    print("cycles spread", spread(ref, M))
    print("live   spread", spread(live, M))
    W, H = live.size
    sheet = Image.new("RGBA", (W * 2, H * 2))
    for row, bg in enumerate([(236, 236, 236, 255), (24, 26, 32, 255)]):
        for col, im in enumerate([ref, live]):
            tile = Image.new("RGBA", (W, H), bg)
            tile.alpha_composite(im)
            sheet.paste(tile, (col * W, row * H))
    sheet.convert("RGB").save(sys.argv[2])


if __name__ == "__main__":
    main()
