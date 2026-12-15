# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow"]
# ///
"""Packs Mistereo's animations for the live renderer (snlive.c), from her Blender export (../out/frames.json and the ink
images ../out/ink-<hash>.png that the page writes beside it):

  out/sn-anims.bin   every unique frame's pose, which ink it shows, and its Zzz; every animation's frames, loop and exit
  out/sn-ink.pak     the ink images, 1024 px, in the sprites' .pak format (../../agentkit/spak.py)

sn-anims.bin (little-endian): b"SNAN", u32 version 1, step_ms, frames, anims, inks; then per frame 9 x f32 (gs, lean, roll,
yaw, tx, ty, tz, sq, net), u32 ink index, u32 fx count, 3 x (5 x f32: x, y, z, size, alpha); then per animation u8 name
length, the name, u32 frame count, u32 frame indices, i32 loop at, loop to, loop percent (-1: none), i32 exit (-1: none).

  uv run bake_anims.py
"""
import json
import pathlib
import struct
import sys

from PIL import Image

HERE = pathlib.Path(__file__).resolve().parent
SRC = HERE.parent / "out"
OUT = HERE / "out"
sys.path.insert(0, str(HERE.parents[1] / "agentkit"))
from spak import write_pak  # noqa: E402


def main():
    doc = json.loads((SRC / "frames.json").read_text(encoding="utf-8"))
    inks = sorted({f["ink"] for f in doc["frames"]})
    ink_ix = {h: i for i, h in enumerate(inks)}
    OUT.mkdir(exist_ok=True)
    with open(OUT / "sn-anims.bin", "wb") as f:
        f.write(b"SNAN" + struct.pack("<5I", 1, doc["step"], len(doc["frames"]), len(doc["anims"]), len(inks)))
        for fr in doc["frames"]:
            t = fr["t"]
            f.write(struct.pack("<9f", fr["gs"], fr["lean"], fr["roll"], fr["yaw"], t[0], t[1], t[2], fr["sq"], fr["net"]))
            fx = fr["fx"][:3]
            f.write(struct.pack("<2I", ink_ix[fr["ink"]], len(fx)))
            for k in range(3):
                e = fx[k] if k < len(fx) else {"c": [0, 0, 0], "size": 0, "a": 0}
                f.write(struct.pack("<5f", *e["c"], e["size"], e["a"]))
        for an in doc["anims"]:
            name = an["name"].encode()
            f.write(struct.pack("<B", len(name)) + name + struct.pack("<I", len(an["frames"])))
            f.write(struct.pack(f"<{len(an['frames'])}I", *an["frames"]))
            lp = an["loop"] or [-1, -1, -1]
            f.write(struct.pack("<4i", lp[0], lp[1], lp[2], an["exit"] if an["exit"] is not None else -1))
    cells = [Image.open(SRC / f"ink-{h}.png").convert("RGBA").resize((1024, 1024), Image.LANCZOS) for h in inks]
    size = write_pak(OUT / "sn-ink.pak", cells, 1024, 1024, 1)
    print(f"sn-anims.bin: {len(doc['frames'])} frames, {len(doc['anims'])} animations; sn-ink.pak: {len(inks)} inks, {size / 1e6:.1f} MB")


if __name__ == "__main__":
    main()
