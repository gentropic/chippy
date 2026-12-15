# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "openexr"]
# ///
"""Bakes Mistereo's studio for the live renderer (snlive.c): out/sn-studio.env, in the format of Chip's studio.env (CEN2).

Her Blender lighting (../blender/render_frames.py): Blender's studio.exr at strength 0.5, turned 180 degrees; the key and
rim area lights (the strip light the acetate mirrors is drawn by snlive.c itself, as a rectangle: here it would be
thinner than a texel). The reflections (8 GGX-prefiltered levels)
carry all of it; the diffuse SH carries the HDRI only (the renderer lights the key and rim itself, with a shadow).
Directions are Blender's (z up), as in Chip's file.

  uv run bake.py [blender install dir]
  uv run bake.py --web [blender install dir]   the web player's studio (../../web/env/stereonet-studio.hdr)
"""
import math
import pathlib
import struct
import sys

import numpy as np

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1] / "chip" / "live"))
import bake as chip  # noqa: E402  (Chip's bake: read_exr, dirs, downsample, blur_ggx, sh9, ROUGH_LEVELS)

OUT = HERE / "out"
S = 1 / 1200                                   # page units -> metres
LEAN, BOARD = 0.2, 120                         # her rest pose
CAM = np.array([190, 150, 290.0])              # angle B, page units (sn.js CAM)


def B(v):   # page (x, y up, z to the viewer) -> Blender (x, -z, y)
    v = np.asarray(v, float)
    return np.array([v[0], -v[2], v[1]])


def norm(v):
    return v / np.linalg.norm(v)


def lights():
    """[(kind, params, radiance)] in Blender coordinates relative to her board's centre."""
    c = B([0, BOARD / 2 * math.cos(LEAN), -BOARD / 2 * math.sin(LEAN)]) * S
    tgt = B([0, 60, 0]) * S
    out = []
    for off, size, watts in (((-0.22, -0.18, 0.3), 0.12, 9.0), ((0.2, 0.3, 0.18), 0.1, 1.5)):   # key, rim
        p = tgt + np.array(off) - c
        out.append(("disc", (norm(p), math.atan(size / 2 / np.linalg.norm(p))), watts / (math.pi * size * size)))
    # the strip: where the acetate mirrors it into the camera (render_frames.strip_light)
    n = norm(B([0, math.sin(LEAN), math.cos(LEAN)])); up = norm(B([0, math.cos(LEAN), -math.sin(LEAN)])); right = np.array([1.0, 0, 0])
    v = norm(B(CAM) * S - c); r = 2 * v.dot(n) * n - v
    loc = r * 0.35 + up * 0.06 - right * 0.04                        # relative to c
    Zl = -norm(-loc)                                                  # the light's local -Z points at her
    Yl = norm(np.array([0, 0, 1.0]) - np.array([0, 0, 1.0]).dot(Zl) * Zl); Xl = np.cross(Yl, Zl)
    a = 0.6; X2 = Xl * math.cos(a) + Yl * math.sin(a); Y2 = -Xl * math.sin(a) + Yl * math.cos(a)
    if STRIP: out.append(("rect", (loc, Zl, X2, Y2, 0.15, 0.006), 2.0 / (math.pi * 0.3 * 0.012)))
    return out


STRIP = False   # the strip is thinner than a texel here: snlive.c hits it as a real rectangle in the acetate's reflection


def add_lights(img):
    h, w, _ = img.shape
    D, _ = chip.dirs(w, h)
    out = img.copy()
    for kind, prm, L in lights():
        if kind == "disc":
            d0, ang = prm
            a = np.arccos(np.clip(D @ d0, -1, 1))
            out += np.clip((ang - a) / (ang * 0.25) + 0.5, 0, 1)[..., None] * L
        else:
            loc, Zl, X2, Y2, hx, hy = prm
            dn = D @ Zl
            t = np.where(np.abs(dn) > 1e-6, loc.dot(Zl) / np.where(np.abs(dn) > 1e-6, dn, 1), -1)
            P = D * t[..., None] - loc
            inside = (t > 0) & (np.abs(P @ X2) < hx) & (np.abs(P @ Y2) < hy * 3)   # a little wider: the map is coarse
            out += inside[..., None] * L / 3
    return out


def main(blender):
    import glob, os
    exr = next(iter(glob.glob(os.path.join(blender, "*", "datafiles", "studiolights", "world", "studio.exr"))))
    img = chip.read_exr(exr) * 0.5
    img = np.roll(img, img.shape[1] // 2, axis=1)                 # the world turned 180 degrees about the vertical
    base = add_lights(chip.downsample(img, 256, 128))
    levels = []
    for r in chip.ROUGH_LEVELS:
        levels.append(base if r < 0.06 else chip.blur_ggx(base, r))
        print(f"  roughness {r}", flush=True)
    sh = chip.sh9(chip.downsample(img, 128, 64))
    OUT.mkdir(exist_ok=True)
    with open(OUT / "sn-studio.env", "wb") as f:
        f.write(b"CEN2" + struct.pack("<3I", 256, 128, len(chip.ROUGH_LEVELS)))
        f.write(np.array(chip.ROUGH_LEVELS, "<f4").tobytes())
        for lv in levels:
            f.write(lv.astype("<f4").tobytes())
        f.write(sh.astype("<f4").tobytes())
    print("out/sn-studio.env", [(k, round(L, 1)) for k, _, L in lights()])


def web_env(blender, w=512, h=256):
    """For the web player (../../web/env/stereonet-studio.hdr): her studio (the HDRI turned 180, key and rim painted in) in
    three.js's equirect orientation (u = atan2(z, x) / 2pi + 0.5, v = asin(y) / pi + 0.5, top row = up; three.js (x, y, z) =
    Blender (x, -z, y)). The strip is a RectAreaLight there. Lights are placed relative to her board, as for snlive."""
    import glob, os
    sys.path.insert(0, str(HERE.parents[1] / "chip" / "live"))
    exr = next(iter(glob.glob(os.path.join(blender, "*", "datafiles", "studiolights", "world", "studio.exr"))))
    src = np.roll(chip.read_exr(exr) * 0.5, chip.read_exr(exr).shape[1] // 2, axis=1)
    SH, SW, _ = src.shape
    u = (np.arange(w) + 0.5) / w; v = 1 - (np.arange(h) + 0.5) / h
    phi, lat = np.meshgrid((u - 0.5) * 2 * np.pi, (v - 0.5) * np.pi)
    x, y, z = np.cos(lat) * np.cos(phi), np.sin(lat), np.cos(lat) * np.sin(phi)
    Bd = np.stack([x, -z, y], -1)
    su = np.arctan2(Bd[..., 1], -Bd[..., 0]) / (2 * np.pi) + 0.5
    sv = 0.5 - np.arcsin(np.clip(Bd[..., 2], -1, 1)) / np.pi
    img = src[np.clip((sv * SH).astype(int), 0, SH - 1), np.clip((su * SW).astype(int), 0, SW - 1)]
    for kind, prm, L in lights():
        if kind != "disc": continue
        d0, ang = prm
        a = np.arccos(np.clip(Bd @ d0, -1, 1))
        img += np.clip((ang - a) / (ang * 0.25) + 0.5, 0, 1)[..., None] * L
    out = HERE.parents[1] / "web" / "env"; out.mkdir(exist_ok=True)
    chip.write_hdr(out / "stereonet-studio.hdr", img)
    print(f"web/env/stereonet-studio.hdr {w}x{h}: mean {img.mean((0, 1)).round(3)}, max {img.max():.1f}")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--web"]:
        web_env(sys.argv[2] if len(sys.argv) > 2 else r"C:\Program Files\Blender Foundation\Blender 5.3")
        sys.exit()
    main(sys.argv[1] if len(sys.argv) > 1 else r"C:\Program Files\Blender Foundation\Blender 5.3")
