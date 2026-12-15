# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow"]
# ///
"""Packs a character's Blender frames into the player's format: <app>/out/<name>.pak (sprites, PNG per cell) + <name>.txt.

Reads <app>/out/frames.json (from the character's page) and <app>/out/frames/<key>.png + <key>.fx.json (from its
blender/render_frames.py). A frame's key is its "key" field, or else a hash of its geometry (Mr Variogram's export).
Resizes each render to the sprite size, draws the frame's 2D effects (knock ripples, sparkles, dust, Zzz, the blast),
deduplicates, and writes the sprites (.pak, see spak.py; --bmp writes the old uncompressed 32-bit atlas instead) and the
manifest with sounds, loop branches and exits.
  uv run pack.py <app dir> <name> [--density N] [--bmp]     N = 2 makes an @2x set (<name>@2x.*) from the 2x renders
"""
import argparse
import hashlib
import json
import math
import pathlib
import struct

from PIL import Image, ImageDraw, ImageFilter, ImageFont

from spak import write_pak

BALLOON = "BALLOON 2 28 0 0 0 255 255 225 0 0 0 -13 400 MS Sans Serif"
try:
    FONT = "arialbd.ttf"
    ImageFont.truetype(FONT, 10)
except OSError:
    FONT = None


def star(d, x, y, r, fill):
    pts = []
    for i in range(8):
        a = i * math.pi / 4 - math.pi / 2
        rr = r if i % 2 == 0 else r * 0.32
        pts.append((x + rr * math.cos(a), y + rr * math.sin(a)))
    d.polygon(pts, fill=fill)


def draw_fx(img, fx, density):
    """Effects on their own layer at 4x, then down: soft edges at sprite size. fx coordinates are in 1x sprite pixels."""
    if not fx:
        return img
    W, H = img.size
    k = 4
    layer = Image.new("RGBA", (W * k, H * k), (0, 0, 0, 0))
    d = ImageDraw.Draw(layer)
    for kind, x, y, size, a in fx:
        m = k * density
        x, y, s, al = x * m, y * m, max(0.5, size) * m, int(255 * max(0, min(1, a)))
        if al <= 0:
            continue
        if kind == "ring":
            d.ellipse((x - s, y - s, x + s, y + s), outline=(200, 228, 255, al), width=max(2, int(1.6 * m)))
        elif kind == "star":
            star(d, x, y, s, (255, 244, 190, al))
        elif kind == "boom":
            star(d, x, y, s, (255, 196, 60, al))
            star(d, x, y, s * 0.6, (255, 240, 170, al))
        elif kind == "puff":
            d.ellipse((x - s, y - s, x + s, y + s), fill=(205, 196, 186, int(al * 0.8)))
        elif kind == "z" and FONT:
            d.text((x, y), "Z", font=ImageFont.truetype(FONT, max(6, int(s * 1.6))), fill=(80, 86, 120, al), anchor="mm")
    layer = layer.filter(ImageFilter.GaussianBlur(0.3 * k)).resize((W, H), Image.LANCZOS)
    return Image.alpha_composite(img, layer)


def frame_key(f):
    return f.get("key") or hashlib.sha1(json.dumps(f, sort_keys=True).encode()).hexdigest()[:16]


def pack(app: pathlib.Path, name: str, density: int = 1, bmp: bool = False, display: str | None = None, prep=None):
    """prep: an optional function(img) -> img applied to each rendered frame before effects (e.g. fading a shadow at the edges)."""
    out = app / "out"
    doc = json.loads((out / "frames.json").read_text(encoding="utf-8"))
    FW, FH = doc["size"][0] * density, doc["size"][1] * density
    sprites, missing = {}, []
    for k, f in enumerate(doc["frames"]):
        key = frame_key(f)
        png = out / "frames" / f"{key}.png"
        if not png.exists():
            missing.append(k)
            continue
        img = Image.open(png).convert("RGBA")
        if img.size != (FW, FH):
            img = img.resize((FW, FH), Image.LANCZOS)
        if prep:
            img = prep(img)
        fxp = out / "frames" / f"{key}.fx.json"
        sprites[k] = draw_fx(img, json.loads(fxp.read_text()) if fxp.exists() else [], density)
    if missing:
        raise SystemExit(f"{len(missing)} frames not rendered yet (first: {missing[:5]}); run blender/render_frames.py")
    uniq, by_hash, slot, clipped = [], {}, {}, set()
    for k, im in sprites.items():
        h = hashlib.sha1(im.tobytes()).hexdigest()
        if h not in by_hash:
            by_hash[h] = len(uniq)
            uniq.append(im)
        slot[k] = by_hash[h]
        a = im.getchannel("A")
        edges = [a.crop(r) for r in ((0, 0, FW, 1), (0, FH - 1, FW, FH), (0, 0, 1, FH), (FW - 1, 0, FW, FH))]
        if max(max(e.get_flattened_data()) for e in edges) > 40:
            clipped.add(k)
    cols = 4096 // FW
    AW, AH = cols * FW, math.ceil(len(uniq) / cols) * FH
    base = name if density == 1 else f"{name}@{density}x"
    if bmp:
        atlas = Image.new("RGBA", (AW, AH), (0, 0, 0, 0))
        for i, im in enumerate(uniq):
            atlas.paste(im, ((i % cols) * FW, (i // cols) * FH))
        raw, stride = atlas.tobytes("raw", "BGRA"), AW * 4   # 32-bit BI_RGB bottom-up, 4th byte = straight alpha
        with open(out / f"{base}.bmp", "wb") as f:
            f.write(b"BM" + struct.pack("<IHHI", 54 + stride * AH, 0, 0, 54))
            f.write(struct.pack("<IiiHHIIiiII", 40, AW, AH, 1, 32, 0, stride * AH, 2835, 2835, 0, 0))
            for y in range(AH - 1, -1, -1):
                f.write(raw[y * stride:(y + 1) * stride])
        size = 54 + stride * AH
    else:
        size = write_pak(out / f"{base}.pak", uniq, FW, FH, cols)
    pos = lambda i: f"{(i % cols) * FW} {(i // cols) * FH}"
    lines = [f"CHAR {FW} {FH} {len(doc['sounds'])} {len(doc['anims'])}", BALLOON] + ([f"NAME {display}"] if display else [])
    if density != 1:
        lines.append(f"DENSITY {density}")
    lines += [f"STATE {s} {len(l)} {' '.join(l)}" for s, l in doc["states"].items()]
    clipped_anims = {}
    for an in doc["anims"]:
        snd = {}
        for fi, s in an["snd"]:
            snd.setdefault(fi, s)
        lines.append(f"ANIM {an['name']} 2 - {len(an['frames'])}")
        for i, k in enumerate(an["frames"]):
            if k in clipped:
                clipped_anims[an["name"]] = clipped_anims.get(an["name"], 0) + 1
            exit_ = an["exit"] if an["exit"] is not None and i < an["exit"] else -2
            br = [an["loop"][1], an["loop"][2]] if an["loop"] and i == an["loop"][0] else []
            lines.append(f"F {doc['step'] // 10} {pos(slot[k])} {snd.get(i, -1)} {exit_} {len(br) // 2} {' '.join(map(str, br))}".rstrip())
    (out / f"{base}.txt").write_text("\n".join(lines) + "\n", encoding="ascii")
    return {"name": base, "anims": len(doc["anims"]), "rendered": len(sprites), "unique_sprites": len(uniq),
            "format": "bmp" if bmp else "pak", "mb": round(size / 1e6, 1), "clipped": clipped_anims}


if __name__ == "__main__":
    ap = argparse.ArgumentParser()
    ap.add_argument("app", type=pathlib.Path)
    ap.add_argument("name")
    ap.add_argument("--density", type=int, default=1)
    ap.add_argument("--bmp", action="store_true", help="write the old uncompressed .bmp atlas instead of a .pak")
    ap.add_argument("--display", help="the character's display name (manifest NAME line), e.g. 'Mr Variogram'")
    a = ap.parse_args()
    print(json.dumps(pack(a.app.resolve(), a.name, a.density, a.bmp, a.display)))
