# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow", "numpy"]
# ///
"""Mistereo live (snlive.exe --shot) next to her Cycles rest frame, on white: out/compare.png. Extra args go to snlive."""
import hashlib, json, pathlib, subprocess, sys
import numpy as np
from PIL import Image

HERE = pathlib.Path(__file__).resolve().parent


def read_bmp(p):   # 32-bit bottom-up BMP with straight alpha in the 4th byte (Pillow drops it)
    b = p.read_bytes(); off = int.from_bytes(b[10:14], "little"); w = int.from_bytes(b[18:22], "little", signed=True); h = int.from_bytes(b[22:26], "little", signed=True)
    a = np.frombuffer(b, np.uint8, w * abs(h) * 4, off).reshape(abs(h), w, 4)[::-1 if h > 0 else 1]
    return Image.fromarray(a[..., [2, 1, 0, 3]].copy(), "RGBA")


def cycles_rest():
    d = json.loads((HERE.parent / "out" / "frames.json").read_text())
    k = hashlib.sha1(json.dumps(d["frames"][0], sort_keys=True).encode()).hexdigest()[:16]
    return Image.open(HERE.parent / "out" / "frames" / f"{k}.png").convert("RGBA")


def main(extra):
    shot = HERE / "out" / "shot.bmp"
    subprocess.run([str(HERE / "out" / "snlive.exe"), "--shot", str(shot), *extra], check=True)
    lv = read_bmp(shot); cy = cycles_rest().resize(lv.size, Image.LANCZOS)
    W, H = lv.size; sheet = Image.new("RGBA", (W * 2, H), (255, 255, 255, 255))
    sheet.alpha_composite(cy, (0, 0)); sheet.alpha_composite(lv, (W, 0))
    sheet.convert("RGB").save(HERE / "out" / "compare.png")
    return cy, lv


if __name__ == "__main__":
    main(sys.argv[1:])
