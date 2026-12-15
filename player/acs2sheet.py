#!/usr/bin/env python3
"""acs2sheet.py - convert a Microsoft Agent 2.0 character (.ACS) into a sprite atlas + manifest.

Reads the .ACS as data only (nothing in it is executed). Outputs, into OUTDIR/<name>/:
  <name>.bmp        32-bit BGRA atlas (bottom-up BMP, straight alpha), one cell per unique
                    composited frame, cell size = character width x height
  <name>.png        same atlas as PNG (for a later JS/Electron player)
  <name>.json       clippy.js-shaped manifest (framesize, overlayCount, sounds, animations)
  <name>.txt        trivial line-based manifest for the C player (chippy.c)
  sounds/<i>.wav    the character's RIFF sounds, as-is
  frames/*.png      with --frames ANIM[,ANIM...]: every frame of those animations, for eyeballing

Format reference: Remy Lebeau, "Microsoft Agent Character Data Specification" (v1.7).
Stdlib only.  Usage:  python acs2sheet.py CLIPPIT.ACS [-o out] [--frames Idle1_1,Wave]
"""
import argparse
import json
import os
import struct
import sys
import zlib


class Reader:
    def __init__(self, data, pos=0):
        self.d = data
        self.p = pos

    def take(self, n):
        b = self.d[self.p:self.p + n]
        if len(b) != n:
            raise ValueError(f"truncated read at {self.p:#x} (+{n})")
        self.p += n
        return b

    def u8(self):  return self.take(1)[0]
    def u16(self): return struct.unpack("<H", self.take(2))[0]
    def s16(self): return struct.unpack("<h", self.take(2))[0]
    def u32(self): return struct.unpack("<I", self.take(4))[0]
    def s32(self): return struct.unpack("<i", self.take(4))[0]

    def string(self):
        n = self.u32()
        if n == 0:
            return ""
        s = self.take(2 * n).decode("utf-16-le", "replace")
        self.take(2)  # null terminator (present only when n > 0)
        return s

    def locator(self):
        return self.u32(), self.u32()

    def guid(self):
        return self.take(16)

    def rgbquad(self):
        b, g, r, _ = self.take(4)
        return (r, g, b)


def decompress(src, out_size):
    """Agent's LZ-style bit-stream decompressor (spec: Compression Algorithm)."""
    if len(src) < 7 or src[0] != 0:
        raise ValueError("bad compressed block")
    out = bytearray()
    nbits = len(src) * 8
    pos = 8  # skip leading 0x00 byte

    def bit():
        nonlocal pos
        v = (src[pos >> 3] >> (pos & 7)) & 1
        pos += 1
        return v

    def bits(n):
        nonlocal pos
        v = 0
        for i in range(n):
            v |= ((src[pos >> 3] >> (pos & 7)) & 1) << i
            pos += 1
        return v

    while pos < nbits:
        if bit() == 0:
            out.append(bits(8))
            continue
        count = 2
        seq = 0
        while seq < 3 and bit() == 1:
            seq += 1
        nb, add = ((6, 1), (9, 65), (12, 577), (20, 4673))[seq]
        off = bits(nb)
        if nb == 20:
            if off == 0xFFFFF:
                break
            count += 1
        off += add
        n = 0
        while bit() == 1:
            n += 1
            if n > 11:
                raise ValueError("bad count prefix")
        if n:
            count += (1 << n) - 1 + bits(n)
        start = len(out) - off
        if start < 0:
            raise ValueError("offset before start of buffer")
        for i in range(count):  # may overlap: copy byte by byte
            out.append(out[start + i])
    if len(out) != out_size:
        raise ValueError(f"decompressed {len(out)} bytes, expected {out_size}")
    return bytes(out)


class Acs:
    def __init__(self, path):
        self.data = open(path, "rb").read()
        r = Reader(self.data)
        if r.u32() != 0xABCDABC3:
            raise ValueError("not an ACS 2.0 file (signature != 0xABCDABC3)")
        self.loc_char = r.locator()
        self.loc_anims = r.locator()
        self.loc_images = r.locator()
        self.loc_audio = r.locator()
        self._char_info()
        self._anim_list()
        self._image_list()
        self._audio_list()
        self._images = {}

    def _char_info(self):
        r = Reader(self.data, self.loc_char[0])
        self.minor, self.major = r.u16(), r.u16()
        loc_local = r.locator()
        self.guid = r.guid()
        self.width, self.height = r.u16(), r.u16()
        self.transparent = r.u8()
        self.flags = r.u32()
        r.u16(); r.u16()  # animation set version
        self.voice = None
        if self.flags & 0x20:
            r.guid(); r.guid(); speed = r.u32(); pitch = r.u16()
            self.voice = {"speed": speed, "pitch": pitch}
            if r.u8():
                r.u16(); r.string(); r.u16(); r.u16(); r.string()
        self.balloon = None
        if self.flags & 0x200:
            lines, cpl = r.u8(), r.u8()
            # balloon colours are COLORREFs (R,G,B,0), unlike the BGR palette quads
            fg, bg, border = (tuple(r.take(4)[:3]) for _ in range(3))
            font = r.string(); fh = r.s32(); fw = r.s32(); r.u8(); r.u8()
            self.balloon = {"lines": lines, "charsPerLine": cpl, "fg": fg, "bg": bg,
                            "border": border, "font": font, "fontHeight": fh, "fontWeight": fw}
        n = r.u32()
        self.palette = [r.rgbquad() for _ in range(n)]
        if r.u8():  # tray icon: skip both ICONIMAGEs
            r.take(r.u32())
            r.take(r.u32())
        self.states = {}
        for _ in range(r.u16()):
            name = r.string()
            self.states[name] = [r.string() for _ in range(r.u16())]
        # localized info
        r = Reader(self.data, loc_local[0])
        self.names = []
        for _ in range(r.u16()):
            lang = r.u16(); name = r.string(); desc = r.string(); r.string()
            self.names.append({"lang": lang, "name": name, "description": desc})

    def _anim_list(self):
        r = Reader(self.data, self.loc_anims[0])
        self.anims = []
        for _ in range(r.u32()):
            name = r.string()
            off, _size = r.locator()
            self.anims.append(self._anim(name, off))

    def _anim(self, listed_name, off):
        r = Reader(self.data, off)
        r.string()  # uppercase name
        transition = r.u8()
        ret = r.string()
        frames = []
        for _ in range(r.u16()):
            imgs = []
            for _ in range(r.u16()):
                imgs.append((r.u32(), r.s16(), r.s16()))
            sound = r.u16()
            dur = r.u16()
            exitf = r.s16()
            branches = [(r.u16(), r.u16()) for _ in range(r.u8())]
            overlays = []
            for _ in range(r.u8()):
                otype = r.u8(); repl = r.u8(); idx = r.u16(); r.u8(); has_rgn = r.u8()
                ox, oy = r.s16(), r.s16(); ow, oh = r.u16(), r.u16()
                if has_rgn:
                    r.take(r.u32())
                overlays.append({"type": otype, "replaceTop": bool(repl), "image": idx,
                                 "x": ox, "y": oy})
            frames.append({"images": imgs, "sound": None if sound == 0xFFFF else sound,
                           "duration": dur, "exit": exitf, "branches": branches,
                           "overlays": overlays})
        return {"name": listed_name, "transition": transition, "return": ret, "frames": frames}

    def _image_list(self):
        r = Reader(self.data, self.loc_images[0])
        self.image_locs = []
        for _ in range(r.u32()):
            loc = r.locator()
            r.u32()  # checksum
            self.image_locs.append(loc[0])

    def _audio_list(self):
        r = Reader(self.data, self.loc_audio[0])
        self.audio_locs = []
        for _ in range(r.u32()):
            loc = r.locator()
            r.u32()
            self.audio_locs.append(loc)

    def image(self, idx):
        """Return (w, h, top-down rows of palette indices as bytes, stride)."""
        if idx in self._images:
            return self._images[idx]
        r = Reader(self.data, self.image_locs[idx])
        r.u8()
        w, h = r.u16(), r.u16()
        compressed = r.u8()
        blob = r.take(r.u32())
        stride = (w + 3) & ~3
        pix = decompress(blob, stride * h) if compressed else blob
        rows = [pix[(h - 1 - y) * stride:(h - 1 - y) * stride + w] for y in range(h)]  # bottom-up
        res = (w, h, rows)
        self._images[idx] = res
        return res

    def audio(self, idx):
        off, size = self.audio_locs[idx]
        return self.data[off:off + size]

    def composite(self, frame_images):
        """Composite a frame into a W*H list of palette indices (-1 = transparent)."""
        W, H, T = self.width, self.height, self.transparent
        canvas = [-1] * (W * H)
        for idx, ox, oy in reversed(frame_images):  # last image is the bottom layer
            w, h, rows = self.image(idx)
            for y in range(h):
                cy = oy + y
                if not 0 <= cy < H:
                    continue
                row = rows[y]
                base = cy * W
                for x in range(w):
                    c = row[x]
                    cx = ox + x
                    if c != T and 0 <= cx < W:
                        canvas[base + cx] = c
        return canvas


def write_bmp(path, w, h, bgra_rows):
    """32-bit BI_RGB bottom-up BMP; 4th byte is straight alpha."""
    stride = w * 4
    size = 54 + stride * h
    with open(path, "wb") as f:
        f.write(b"BM" + struct.pack("<IHHI", size, 0, 0, 54))
        f.write(struct.pack("<IiiHHIIiiII", 40, w, h, 1, 32, 0, stride * h, 2835, 2835, 0, 0))
        for y in range(h - 1, -1, -1):
            f.write(bgra_rows[y])


def write_png(path, w, h, rgba_rows):
    raw = b"".join(b"\x00" + bytes(r) for r in rgba_rows)

    def chunk(t, d):
        c = t + d
        return struct.pack(">I", len(d)) + c + struct.pack(">I", zlib.crc32(c) & 0xFFFFFFFF)

    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        f.write(chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)))
        f.write(chunk(b"IDAT", zlib.compress(raw, 9)))
        f.write(chunk(b"IEND", b""))


def canvas_rgba(acs, canvas):
    W, H = acs.width, acs.height
    pal = acs.palette
    rows = []
    for y in range(H):
        row = bytearray(W * 4)
        for x in range(W):
            c = canvas[y * W + x]
            if c >= 0:
                r, g, b = pal[c]
                row[x * 4:x * 4 + 4] = bytes((r, g, b, 255))
        rows.append(row)
    return rows


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("acs")
    ap.add_argument("-o", "--out", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "out"))
    ap.add_argument("--cols", type=int, default=0, help="atlas columns (default: ~square)")
    ap.add_argument("--frames", default="", help="comma list of animations to dump frame PNGs for")
    ap.add_argument("--no-png", action="store_true")
    a = ap.parse_args()

    acs = Acs(a.acs)
    name = os.path.splitext(os.path.basename(a.acs))[0].lower()
    outdir = os.path.join(a.out, name)
    os.makedirs(os.path.join(outdir, "sounds"), exist_ok=True)
    W, H = acs.width, acs.height
    print(f"{name}: {W}x{H}, {len(acs.anims)} animations, {len(acs.image_locs)} images, "
          f"{len(acs.audio_locs)} sounds, palette {len(acs.palette)}, transparent idx {acs.transparent}")

    # unique composited frames -> atlas cells
    cell_of = {}
    cells = []
    for an in acs.anims:
        for fr in an["frames"]:
            key = tuple(fr["images"])
            if key and key not in cell_of:
                cell_of[key] = len(cells)
                cells.append(key)
    n = len(cells)
    cols = a.cols or max(1, int((n * H / W) ** 0.5 + 0.999))
    rows_n = (n + cols - 1) // cols
    AW, AH = cols * W, rows_n * H
    print(f"atlas: {n} unique frames, {cols}x{rows_n} cells, {AW}x{AH} px")

    atlas = [bytearray(AW * 4) for _ in range(AH)]  # RGBA
    for i, key in enumerate(cells):
        cx, cy = (i % cols) * W, (i // cols) * H
        for y, row in enumerate(canvas_rgba(acs, acs.composite(list(key)))):
            atlas[cy + y][cx * 4:(cx + W) * 4] = row

    def pos(key):
        i = cell_of[key]
        return (i % cols) * W, (i // cols) * H

    if not a.no_png:
        write_png(os.path.join(outdir, name + ".png"), AW, AH, atlas)
    bgra = []
    for row in atlas:
        b = bytearray(row)
        b[0::4], b[2::4] = row[2::4], row[0::4]
        bgra.append(b)
    write_bmp(os.path.join(outdir, name + ".bmp"), AW, AH, bgra)
    try:   # the player prefers <name>.pak (PNG per cell, ~10x smaller); needs Pillow: uv run --with pillow acs2sheet.py ...
        sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "agentkit"))
        from spak import bmp_to_pak
        PAK = True
    except ImportError:
        PAK = False

    for i in range(len(acs.audio_locs)):
        with open(os.path.join(outdir, "sounds", f"{i}.wav"), "wb") as f:
            f.write(acs.audio(i))

    # clippy.js-shaped manifest
    anims_js = {}
    for an in acs.anims:
        frames = []
        for fr in an["frames"]:
            o = {"duration": fr["duration"] * 10}
            if fr["images"]:
                o["images"] = [list(pos(tuple(fr["images"])))]
            if fr["sound"] is not None:
                o["sound"] = str(fr["sound"])
            if fr["exit"] >= 0:
                o["exitBranch"] = fr["exit"]
            if fr["branches"]:
                o["branching"] = {"branches": [{"frameIndex": fi, "weight": wt} for fi, wt in fr["branches"]]}
            frames.append(o)
        a_js = {"frames": frames}
        if an["transition"] == 1:
            a_js["useExitBranching"] = True
        if an["transition"] == 0 and an["return"]:
            a_js["returnAnimation"] = an["return"]
        anims_js[an["name"]] = a_js
    manifest = {
        "name": next((n["name"] for n in acs.names if n["lang"] & 0x3FF == 9),
                     acs.names[0]["name"] if acs.names else name),
        "balloon": acs.balloon,
        "framesize": [W, H],
        "overlayCount": 1,
        "atlas": name + ".png",
        "sounds": [str(i) for i in range(len(acs.audio_locs))],
        "states": acs.states,
        "animations": anims_js,
    }
    with open(os.path.join(outdir, name + ".json"), "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=1)

    # C-player manifest: one token-separated record per line, names have no spaces
    with open(os.path.join(outdir, name + ".txt"), "w", encoding="ascii", errors="replace", newline="\n") as f:
        f.write(f"CHAR {W} {H} {len(acs.audio_locs)} {len(acs.anims)}\n")
        if acs.balloon:
            b = acs.balloon
            f.write("BALLOON %d %d %d %d %d %d %d %d %d %d %d %d %d %s\n" % (
                b["lines"], b["charsPerLine"], *b["fg"], *b["bg"], *b["border"],
                b["fontHeight"], b["fontWeight"], b["font"]))
        for st, names in acs.states.items():
            f.write(f"STATE {st.replace(' ', '_')} {len(names)} {' '.join(names)}\n")
        for an in acs.anims:
            f.write(f"ANIM {an['name']} {an['transition']} {an['return'] or '-'} {len(an['frames'])}\n")
            for fr in an["frames"]:
                x, y = pos(tuple(fr["images"])) if fr["images"] else (-1, -1)
                snd = -1 if fr["sound"] is None else fr["sound"]
                br = " ".join(f"{fi} {wt}" for fi, wt in fr["branches"])
                f.write(f"F {fr['duration']} {x} {y} {snd} {fr['exit']} {len(fr['branches'])} {br}".rstrip() + "\n")
    if PAK:   # needs the manifest written first (it reads the cell size and which cells are used)
        import pathlib
        print("pak:", bmp_to_pak(pathlib.Path(outdir, name + ".bmp").resolve()))
    else:
        print("no Pillow: wrote only the .bmp atlas (run with: uv run --with pillow acs2sheet.py ...)")

    if a.frames:
        fdir = os.path.join(outdir, "frames")
        os.makedirs(fdir, exist_ok=True)
        want = {s.strip().lower() for s in a.frames.split(",")}
        for an in acs.anims:
            if an["name"].lower() in want:
                for i, fr in enumerate(an["frames"]):
                    if fr["images"]:
                        write_png(os.path.join(fdir, f"{an['name']}_{i:02d}.png"), W, H,
                                  canvas_rgba(acs, acs.composite(fr["images"])))

    print("animations:", ", ".join(an["name"] for an in acs.anims))
    print("states:", {k: len(v) for k, v in acs.states.items()})
    print("wrote", outdir)


if __name__ == "__main__":
    sys.exit(main())
