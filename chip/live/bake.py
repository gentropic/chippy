# /// script
# requires-python = ">=3.10"
# dependencies = ["numpy", "openexr"]
# ///
"""Bakes what the live renderer needs to draw Chip like his Blender frames:

  out/chip-rest.mesh   his rest pose (the page's glTF export: him, the slab, the knob), in page units, grouped by material
  out/studio.env       Blender's bundled studio HDRI (what his steel reflects): the equirect at two blurs + diffuse SH
  ../../web/env/studio-lit.hdr   for the web player: the same HDRI with the key and rim area lights painted in, in
                       three.js's equirect orientation (y up), as Radiance RGBE; three.js prefilters it (PMREM, GGX).
                       studio.exr is CC0 (Greg Zaal, Poly Haven, bundled with Blender)

  uv run bake.py [blender install dir]
  uv run bake.py --web [blender install dir]    only the web environment

.mesh: b"CMSH", u32 groups; per group: u32 material, u32 vertices, u32 indices, then positions, normals, colours
(3 x f32 each per vertex) and u32 indices. Materials: 0 steel, 1 grip, 2 white, 3 black, 4 rock, 5 chrome, 6 lid.
.env: b"CEN2", u32 w, h, levels; f32 roughness per level; then each level's equirect (w x h RGB f32, the reflections
pre-blurred for that roughness, Blender's key and rim area lights included: they show in the steel); then 9 x RGB f32 of SH
(diffuse irradiance, the HDRI only).
Directions are Blender's (z up); the renderer turns page directions (y up) into those.
"""
import glob
import json
import os
import pathlib
import struct
import sys

import numpy as np

HERE = pathlib.Path(__file__).resolve().parent
CHIP = HERE.parent
OUT = HERE / "out"
MAT = {"steel": 0, "grip": 1, "white": 2, "black": 3, "rock": 4, "chrome": 5, "lid": 6}
COMP = {5120: np.int8, 5121: np.uint8, 5122: np.int16, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
NCOMP = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}


def read_glb(path):
    b = pathlib.Path(path).read_bytes()
    n = struct.unpack_from("<I", b, 12)[0]
    js = json.loads(b[20:20 + n])
    bn = struct.unpack_from("<I", b, 20 + n)[0]
    return js, b[28 + n:28 + n + bn]


def accessor(js, binc, i):
    a = js["accessors"][i]
    bv = js["bufferViews"][a["bufferView"]]
    dt, nc = COMP[a["componentType"]], NCOMP[a["type"]]
    off = bv.get("byteOffset", 0) + a.get("byteOffset", 0)
    stride = bv.get("byteStride", 0) or np.dtype(dt).itemsize * nc
    raw = np.frombuffer(binc, dtype=np.uint8, count=stride * (a["count"] - 1) + np.dtype(dt).itemsize * nc, offset=off)
    out = np.lib.stride_tricks.as_strided(raw, shape=(a["count"], np.dtype(dt).itemsize * nc), strides=(stride, 1)).copy()
    arr = out.view(dt).reshape(a["count"], nc).astype(np.float64)
    if a.get("normalized"):
        arr /= np.iinfo(dt).max
    return arr


def node_matrix(n):
    if "matrix" in n:
        return np.array(n["matrix"], float).reshape(4, 4).T
    t = np.array(n.get("translation", [0, 0, 0]), float)
    x, y, z, w = n.get("rotation", [0, 0, 0, 1])
    s = np.array(n.get("scale", [1, 1, 1]), float)
    r = np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                  [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                  [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
    m = np.eye(4)
    m[:3, :3] = r * s
    m[:3, 3] = t
    return m


def meshes(path, groups):
    js, binc = read_glb(path)
    scene = js["scenes"][js.get("scene", 0)]

    def walk(ni, parent):
        n = js["nodes"][ni]
        m = parent @ node_matrix(n)
        if "mesh" in n:
            for pr in js["meshes"][n["mesh"]]["primitives"]:
                name = js["materials"][pr["material"]]["name"].split(".")[0] if "material" in pr else "steel"
                p = accessor(js, binc, pr["attributes"]["POSITION"])
                nr = accessor(js, binc, pr["attributes"]["NORMAL"]) if "NORMAL" in pr["attributes"] else np.zeros_like(p)
                c = accessor(js, binc, pr["attributes"]["COLOR_0"])[:, :3] if "COLOR_0" in pr["attributes"] else np.ones_like(p)
                ix = accessor(js, binc, pr["indices"])[:, 0].astype(np.uint32) if "indices" in pr else np.arange(len(p), dtype=np.uint32)
                pw = (np.c_[p, np.ones(len(p))] @ m.T)[:, :3]
                nm = np.linalg.inv(m[:3, :3]).T
                nw = nr @ nm.T
                nw /= np.maximum(np.linalg.norm(nw, axis=1, keepdims=True), 1e-12)
                groups.append((MAT.get(name, 0), pw, nw, c, ix))
        for ch in n.get("children", []):
            walk(ch, m)
    for ni in scene["nodes"]:
        walk(ni, np.eye(4))


def bake_mesh():
    d = json.loads((CHIP / "out" / "frames.json").read_text(encoding="utf-8"))
    a = next(x for x in d["anims"] if x["name"] == "RestPose")
    key = d["frames"][a["frames"][0]]["key"]
    groups = []
    for p in (CHIP / "out" / "glb" / f"{key}.glb", CHIP / "out" / "glb" / "slab.glb", CHIP / "out" / "glb" / "knob.glb"):
        meshes(p, groups)
    with open(OUT / "chip-rest.mesh", "wb") as f:
        f.write(b"CMSH" + struct.pack("<I", len(groups)))
        for mat, p, n, c, ix in groups:
            f.write(struct.pack("<3I", mat, len(p), len(ix)))
            for arr in (p, n, c):
                f.write(arr.astype("<f4").tobytes())
            f.write(ix.astype("<u4").tobytes())
    lo, hi = np.min([g[1].min(0) for g in groups], 0), np.max([g[1].max(0) for g in groups], 0)
    print(f"chip-rest.mesh: {len(groups)} groups, {sum(len(g[1]) for g in groups)} vertices, bounds {lo.round(1)} .. {hi.round(1)}")
    (OUT / "camera.json").write_text(json.dumps({"camera": d["camera"], "size": d["size"]}))


def read_exr(path):
    import OpenEXR
    with OpenEXR.File(str(path)) as f:
        ch = f.channels()
        if "RGB" in ch:
            return np.asarray(ch["RGB"].pixels, np.float64)
        return np.stack([np.asarray(ch[k].pixels, np.float64) for k in ("R", "G", "B")], -1)


def dirs(w, h):   # equirect pixel centres -> Blender directions (z up), Blender's mapping
    u = (np.arange(w) + 0.5) / w
    v = (np.arange(h) + 0.5) / h
    phi = (u - 0.5) * 2 * np.pi          # Blender: u = atan2(dir.y, -dir.x) / 2pi + 0.5
    th = (0.5 - v) * np.pi               # v from the top: latitude
    P, T = np.meshgrid(phi, th)
    return np.stack([-np.cos(T) * np.cos(P), np.cos(T) * np.sin(P), np.sin(T)], -1), np.cos(T)


def downsample(img, w, h):
    H, W, _ = img.shape
    return img[: H // h * h, : W // w * w].reshape(h, H // h, w, W // w, 3).mean((1, 3))


def blur_ggx(img, rough):
    """Pre-blur for a GGX reflection of this roughness: weight each direction by the GGX distribution of the half-angle
    between it and the reflected ray (alpha = roughness^2). Unlike a cos^n lobe it has long tails, which is what spreads
    the HDRI's tiny bright lamps over the steel in Cycles, more or less with the roughness: the smudges."""
    h, w, _ = img.shape
    D, wt = dirs(w, h)
    Df = D.reshape(-1, 3)
    a2 = (rough * rough) ** 2
    src = (img * wt[..., None]).reshape(-1, 3)
    out = np.zeros_like(Df)
    for i in range(0, len(Df), 512):
        c = np.clip(Df[i:i + 512] @ Df.T, -1, 1)
        ch2 = (1 + c) / 2                                   # cos^2 of the half-angle
        k = a2 / (np.pi * (ch2 * (a2 - 1) + 1) ** 2) * (c > 0)
        out[i:i + 512] = (k @ src) / (k @ wt.reshape(-1))[:, None]
    return out.reshape(h, w, 3)


def blur(img, power):   # convolve with a cos^power lobe over the sphere (brute force at this size)
    h, w, _ = img.shape
    D, wt = dirs(w, h)
    Df = D.reshape(-1, 3)
    src = (img * wt[..., None]).reshape(-1, 3)
    out = np.zeros_like(Df)
    for i in range(0, len(Df), 512):
        k = np.clip(Df[i:i + 512] @ Df.T, 0, 1) ** power
        out[i:i + 512] = (k @ src) / (k @ wt.reshape(-1))[:, None]
    return out.reshape(h, w, 3)


def sh9(img):
    h, w, _ = img.shape
    D, wt = dirs(w, h)
    x, y, z = D[..., 0], D[..., 1], D[..., 2]
    basis = [0.282095 * np.ones_like(x), 0.488603 * y, 0.488603 * z, 0.488603 * x, 1.092548 * x * y, 1.092548 * y * z,
             0.315392 * (3 * z * z - 1), 1.092548 * x * z, 0.546274 * (x * x - y * y)]
    dA = wt * (2 * np.pi / w) * (np.pi / h)
    return np.array([(img * (b * dA)[..., None]).sum((0, 1)) for b in basis])


ROUGH_LEVELS = [0.05, 0.1, 0.15, 0.2, 0.25, 0.32, 0.45, 0.7]   # the reflection blur levels the renderer picks between
LIGHTS = [((-4, -5, 5), 4, 700), ((3, 5, 3), 3, 600)]   # materials.studio(): Blender offsets from the target (m), size, watts


def add_lights(img):
    """Cycles shows the area lights in reflections: add them as patches of radiance P / (pi A), at their direction and size."""
    h, w, _ = img.shape
    D, _ = dirs(w, h)
    out = img.copy()
    for off, size, watts in LIGHTS:
        o = np.array(off, float)
        dist = np.linalg.norm(o)
        ang = np.arctan(size / 2 / dist)
        cosd = np.clip(D @ (o / dist), -1, 1)
        a = np.arccos(cosd)
        edge = np.clip((ang - a) / (ang * 0.25) + 0.5, 0, 1)   # soft-edged disc, about the square's size
        out += edge[..., None] * watts / (np.pi * size * size)
    return out


def bake_env(blender):
    exr = next(iter(glob.glob(os.path.join(blender, "*", "datafiles", "studiolights", "world", "studio.exr"))), None)
    if not exr:
        raise SystemExit("studio.exr not found under " + blender)
    img = read_exr(exr)
    hdri = 0.9   # materials.studio's HDRI strength; the lights come at full strength, so they're folded in before
    base = add_lights(downsample(img, 256, 128) * hdri) / hdri
    levels = []   # the reflections pre-blurred at each roughness, with GGX's own shape (tails included)
    for r in ROUGH_LEVELS:
        levels.append(base if r < 0.06 else blur_ggx(base, r))
        print(f"  roughness {r}", flush=True)
    sh = sh9(downsample(img, 128, 64))   # diffuse: the HDRI only (the renderer lights the key and rim itself)
    with open(OUT / "studio.env", "wb") as f:
        f.write(b"CEN2" + struct.pack("<3I", 256, 128, len(ROUGH_LEVELS)))
        f.write(np.array(ROUGH_LEVELS, "<f4").tobytes())
        for lv in levels:
            f.write(lv.astype("<f4").tobytes())
        f.write(sh.astype("<f4").tobytes())
    print(f"studio.env from {exr}: mean radiance {img.mean((0, 1)).round(3)}")


def write_hdr(path, img):
    """Radiance .hdr (RGBE, flat scanlines), rows from the top."""
    h, w, _ = img.shape
    m = img.max(-1)
    e = np.floor(np.log2(np.maximum(m, 1e-32))) + 1
    sc = np.where(m > 1e-32, 256.0 / np.exp2(e), 0)
    rgbe = np.zeros((h, w, 4), np.uint8)
    rgbe[..., :3] = np.clip(img * sc[..., None], 0, 255).astype(np.uint8)
    rgbe[..., 3] = np.where(m > 1e-32, e + 128, 0).astype(np.uint8)
    with open(path, "wb") as f:
        f.write(f"#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y {h} +X {w}\n".encode())
        f.write(rgbe.tobytes())


def bake_web_env(blender, w=512, h=256, cycles_u=False, name="studio-lit.hdr"):
    """The studio, lights painted in, resampled to three.js's equirect: u = atan2(z, x) / 2pi + 0.5, v = asin(y) / pi + 0.5
    (top row = up). three.js y up, z toward the camera = Blender (x, -z, y)."""
    exr = next(iter(glob.glob(os.path.join(blender, "*", "datafiles", "studiolights", "world", "studio.exr"))))
    src = read_exr(exr)
    SH, SW, _ = src.shape
    u = (np.arange(w) + 0.5) / w
    v = 1 - (np.arange(h) + 0.5) / h
    phi, lat = np.meshgrid((u - 0.5) * 2 * np.pi, (v - 0.5) * np.pi)
    x, y, z = np.cos(lat) * np.cos(phi), np.sin(lat), np.cos(lat) * np.sin(phi)
    B = np.stack([x, -z, y], -1)   # Blender directions
    su = (0.5 - np.arctan2(B[..., 1], B[..., 0]) / (2 * np.pi)) % 1 if cycles_u else np.arctan2(B[..., 1], -B[..., 0]) / (2 * np.pi) + 0.5
    sv = 0.5 - np.arcsin(np.clip(B[..., 2], -1, 1)) / np.pi
    hdri = 0.9
    img = src[np.clip((sv * SH).astype(int), 0, SH - 1), np.clip((su * SW).astype(int), 0, SW - 1)] * hdri
    for off, size, watts in LIGHTS:
        o = np.array(off, float); dist = np.linalg.norm(o); ang = np.arctan(size / 2 / dist)
        a = np.arccos(np.clip(B @ (o / dist), -1, 1))
        img += np.clip((ang - a) / (ang * 0.25) + 0.5, 0, 1)[..., None] * watts / (np.pi * size * size)
    out = CHIP.parent / "web" / "env"
    out.mkdir(exist_ok=True)
    write_hdr(out / name, img)
    print(f"web/env/{name} {w}x{h}: mean {img.mean((0, 1)).round(3)}, max {img.max():.1f}")


if __name__ == "__main__":
    if sys.argv[1:2] == ["--web"]:
        bake_web_env(sys.argv[2] if len(sys.argv) > 2 else r"C:\Program Files\Blender Foundation\Blender 5.3")
        sys.exit()
    OUT.mkdir(exist_ok=True)
    bake_mesh()
    bake_env(sys.argv[1] if len(sys.argv) > 1 else r"C:\Program Files\Blender Foundation\Blender 5.3")
