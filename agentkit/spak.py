# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow"]
# ///
"""Sprite .pak files for the player: one PNG per sprite cell, plus an index.

Layout (little-endian): b"SPAK", u32 version (1), u32 W, u32 H, u32 cols, u32 n, u32 offsets[n + 1] (from the start of the
file; cell i is bytes offsets[i]:offsets[i + 1]), then the n PNGs (RGBA, straight alpha, W x H each). A manifest's sprite
at atlas position (x, y) is cell (y // H) * cols + x // W, so manifests written for a .bmp atlas work unchanged.

  uv run spak.py <atlas.bmp>      convert an existing .bmp atlas (and keep the manifest) into <atlas>.pak beside it
"""
import io
import os
import pathlib
import struct
import sys

from PIL import Image


def png_bytes(im: Image.Image) -> bytes:
    b = io.BytesIO()
    im.convert("RGBA").save(b, "PNG", optimize=True)
    return b.getvalue()


def replace_open(src, dst):
    """os.replace that also works when a player has dst open (it opens with delete sharing). Windows refuses a plain
    MoveFileEx over an open file; a POSIX-semantics rename (Windows 10 1709+) unlinks the old name instead, and the player
    keeps reading its old copy until it reloads."""
    if os.name != "nt":
        return os.replace(src, dst)
    import ctypes
    from ctypes import wintypes
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.CreateFileW.restype = wintypes.HANDLE
    k32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
    k32.SetFileInformationByHandle.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
    k32.CloseHandle.argtypes = [wintypes.HANDLE]
    h = k32.CreateFileW(str(src), 0x00010000, 7, None, 3, 0, None)   # DELETE access, share read|write|delete, OPEN_EXISTING
    if h in (None, wintypes.HANDLE(-1).value):
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        name = str(pathlib.Path(dst).resolve()).encode("utf-16-le")
        buf = ctypes.create_string_buffer(20 + len(name) + 2)   # FILE_RENAME_INFO (x64): Flags, pad, RootDirectory, FileNameLength, FileName
        struct.pack_into("<I", buf, 0, 0x1 | 0x2)              # REPLACE_IF_EXISTS | POSIX_SEMANTICS
        struct.pack_into("<I", buf, 16, len(name))
        ctypes.memmove(ctypes.addressof(buf) + 20, name, len(name))
        if not k32.SetFileInformationByHandle(h, 22, buf, len(buf)):   # FileRenameInfoEx
            raise ctypes.WinError(ctypes.get_last_error())
    finally:
        k32.CloseHandle(h)


def write_pak(path, cells, W: int, H: int, cols: int) -> int:
    """cells: W x H RGBA images in cell order. Writes atomically (temp + replace), so a running player keeps its old copy."""
    blobs = [png_bytes(c) for c in cells]
    n = len(blobs)
    off = 24 + 4 * (n + 1)
    offsets = []
    for b in blobs:
        offsets.append(off)
        off += len(b)
    offsets.append(off)
    path = pathlib.Path(path)
    tmp = path.with_suffix(path.suffix + ".tmp")
    with open(tmp, "wb") as f:
        f.write(b"SPAK" + struct.pack("<5I", 1, W, H, cols, n) + struct.pack(f"<{n + 1}I", *offsets))
        for b in blobs:
            f.write(b)
    replace_open(tmp, path)
    return off


def bmp_to_pak(bmp: pathlib.Path) -> dict:
    """An existing atlas + its manifest (same base name, first line CHAR W H ...) -> .pak. Cells past the last used one are dropped."""
    txt = bmp.with_suffix(".txt")
    W, H = map(int, txt.read_text(encoding="ascii", errors="replace").split()[1:3])
    Image.MAX_IMAGE_PIXELS = None
    atlas = Image.open(bmp)
    atlas.load()
    if atlas.mode != "RGBA":   # Pillow reads a 32-bit BI_RGB bmp as RGB: take the 4th byte ourselves
        raw = bmp.read_bytes()
        off, aw, ah = struct.unpack_from("<I", raw, 10)[0], *struct.unpack_from("<ii", raw, 18)
        atlas = Image.frombuffer("RGBA", (aw, abs(ah)), raw[off:off + aw * abs(ah) * 4], "raw", "BGRA", 0, -1 if ah > 0 else 1)
    cols = atlas.width // W
    used = 0
    for line in txt.read_text(encoding="ascii", errors="replace").splitlines():
        if line.startswith("F "):
            x, y = int(line.split()[2]), int(line.split()[3])
            used = max(used, (y // H) * cols + x // W + 1)
    cells = [atlas.crop(((i % cols) * W, (i // cols) * H, (i % cols + 1) * W, (i // cols + 1) * H)) for i in range(used)]
    size = write_pak(bmp.with_suffix(".pak"), cells, W, H, cols)
    return {"pak": str(bmp.with_suffix(".pak")), "cells": used, "mb": round(size / 1e6, 1), "bmp_mb": round(bmp.stat().st_size / 1e6, 1)}


if __name__ == "__main__":
    for a in sys.argv[1:]:
        print(bmp_to_pak(pathlib.Path(a).resolve()))
