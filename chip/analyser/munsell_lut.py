# /// script
# requires-python = ">=3.11"
# dependencies = ["colour-science>=0.4.6", "numpy", "scipy"]
# ///
"""Bake the sRGB -> Munsell lookup table for Chip's analyser (scope.c).

A regular grid over sRGB (N^3 points); each point goes sRGB (D65) -> XYZ -> chromatically adapted to Illuminant C
(the Munsell renotation's illuminant) -> xyY -> Munsell specification, by colour-science's renotation inversion.
Stored per point as three float32: (C cos h, C sin h, V), with h the Munsell hue as an angle (R at 0, going
R YR Y GY G BG B PB P RP). Interpolating in that Cartesian chroma plane keeps hue continuous; the analyser
converts back to hue/value/chroma. Points the inversion can't place (outside the renotation data, mostly the most
saturated blues and purples) are filled from their nearest solved neighbour, and counted.

  uv run munsell_lut.py [N]        writes munsell.lut next to this file (header "MLUT", N, then N^3 x 3 float32)
"""
import struct
import sys
import warnings
from pathlib import Path

import numpy as np
import colour
from colour.notation.munsell import munsell_colour_to_munsell_specification  # noqa: F401  (import check)

warnings.filterwarnings("ignore")
N = int(sys.argv[1]) if len(sys.argv) > 1 else 25
OUT = Path(__file__).with_name("munsell.lut")
# colour-science hue codes -> our order around the circle (R=0 ... RP=9)
ORDER = {7: 0, 6: 1, 5: 2, 4: 3, 3: 4, 2: 5, 1: 6, 10: 7, 9: 8, 8: 9}
C_xy = colour.CCS_ILLUMINANTS["CIE 1931 2 Degree Standard Observer"]["C"]
D65_xy = colour.CCS_ILLUMINANTS["CIE 1931 2 Degree Standard Observer"]["D65"]


def spec_of(rgb):
    XYZ = colour.sRGB_to_XYZ(rgb)
    XYZc = colour.chromatic_adaptation(XYZ, colour.xy_to_XYZ(D65_xy), colour.xy_to_XYZ(C_xy), method="Von Kries", transform="Bradford")
    xyY = colour.XYZ_to_xyY(XYZc)
    if xyY[2] < 1e-4:
        return 0.0, 0.0, 0.0
    hue, value, chroma, code = colour.notation.munsell.xyY_to_munsell_specification(np.clip(xyY, 0, None))
    if np.isnan(hue) or chroma < 1e-3:   # neutral
        return 0.0, 0.0, float(value)
    ang = (ORDER[int(code)] * 10 + hue) / 100 * 2 * np.pi
    return float(chroma * np.cos(ang)), float(chroma * np.sin(ang)), float(value)


def _one(c):
    try:
        return spec_of(np.array(c))
    except Exception:
        return None


def main():
    from multiprocessing import Pool
    g = np.linspace(0, 1, N)
    pts = [(r, gg, b) for r in g for gg in g for b in g]   # r-major: index ((i * N) + j) * N + k
    with Pool() as pool:
        res = pool.map(_one, pts, chunksize=64)
    lut = np.full((N ** 3, 3), np.nan, np.float32)
    bad = 0
    for n, v in enumerate(res):
        if v is None: bad += 1
        else: lut[n] = v
    lut = lut.reshape(N, N, N, 3)
    # fill unsolved points from the nearest solved one (grid distance)
    ok = ~np.isnan(lut[..., 0])
    if (~ok).any():
        from scipy import ndimage
        _, idx = ndimage.distance_transform_edt(~ok, return_indices=True)
        lut = lut[tuple(idx)]
    with open(OUT, "wb") as f:
        f.write(b"MLUT" + struct.pack("<I", N)); f.write(lut.astype("<f4").tobytes())
    print(f"{OUT.name}: N={N}, {N ** 3} points, {bad} filled from neighbours")


if __name__ == "__main__":
    main()
