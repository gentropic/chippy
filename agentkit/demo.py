# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow"]
# ///
"""An animated PNG (APNG) of a character playing some animations, for READMEs: full alpha, so it looks right on
light and dark pages, and anything that can't animate it shows the first frame.

  uv run demo.py <manifest.txt> <out.png> Anim1 Anim2 ... [--gap 600] [--scale 1.0]

Reads the manifest and its .pak (see spak.py), plays each animation's frames in order with their own durations
(loops and branches are taken straight through), with a short rest pose between them.
"""
import argparse
import io
import pathlib
import struct

from PIL import Image


def load(manifest: pathlib.Path):
    W = H = 0
    anims, cur = {}, None
    for line in manifest.read_text(encoding="ascii", errors="replace").splitlines():
        t = line.split()
        if not t:
            continue
        if t[0] == "CHAR":
            W, H = int(t[1]), int(t[2])
        elif t[0] == "ANIM":
            cur = anims.setdefault(t[1], [])
        elif t[0] == "F" and cur is not None:
            cur.append((int(t[1]) * 10, int(t[2]), int(t[3])))   # duration in ms, atlas x, y
    raw = manifest.with_suffix(".pak").read_bytes()
    assert raw[:4] == b"SPAK", "needs the .pak beside the manifest"
    _, w, h, cols, n = struct.unpack_from("<5I", raw, 4)
    offs = struct.unpack_from(f"<{n + 1}I", raw, 24)

    def cell(x, y):
        i = (y // H) * cols + x // W
        return Image.open(io.BytesIO(raw[offs[i]:offs[i + 1]])).convert("RGBA")
    return W, H, anims, cell


def demo(manifest, out, names, gap=600, scale=1.0):
    W, H, anims, cell = load(pathlib.Path(manifest))
    frames, durs = [], []
    rest = anims.get("RestPose", [])[:1]
    for k, name in enumerate(names):
        for d, x, y in ([(gap, *rest[0][1:])] if rest and k else []) + anims[name]:
            if x < 0:
                continue
            im = cell(x, y)
            if scale != 1:
                im = im.resize((round(W * scale), round(H * scale)), Image.LANCZOS)
            if frames and im.tobytes() == frames[-1].tobytes():
                durs[-1] += max(d, 10)        # merge repeats: fewer frames, same timing
            else:
                frames.append(im); durs.append(max(d, 10))
    frames[0].save(out, save_all=True, append_images=frames[1:], duration=durs, loop=0, disposal=1, blend=0, optimize=True)
    return {"out": str(out), "frames": len(frames), "seconds": round(sum(durs) / 1000, 1), "mb": round(pathlib.Path(out).stat().st_size / 1e6, 2)}


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("manifest", type=pathlib.Path)
    ap.add_argument("out", type=pathlib.Path)
    ap.add_argument("anims", nargs="+")
    ap.add_argument("--gap", type=int, default=600, help="rest pose between animations, ms")
    ap.add_argument("--scale", type=float, default=1.0)
    a = ap.parse_args()
    print(demo(a.manifest, a.out, a.anims, a.gap, a.scale))
