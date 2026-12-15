# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow"]
# ///
"""Packs Mistereo for chippy.exe (out/stereonet.pak + .txt, and the @2x set) from the Blender renders, with the shared
packer (../agentkit/pack.py). Run after blender/render_frames.py:  uv run pack.py [--density 2]
"""
import json
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "agentkit"))
from pack import pack  # noqa: E402
from PIL import Image, ImageChops  # noqa: E402


def fade_shadow(img, margin=0.16):
    """The desk shadow (dark, partly transparent pixels from the shadow catcher) fades out toward the frame's edges, so it
    never ends in a hard line; her own pixels (bright, or opaque) are left alone."""
    W, H = img.size
    m = Image.new("L", (W, H), 255)
    ramp = lambda n: [int(255 * min(1, i / (margin * n))) for i in range(n)]
    rx, ry = ramp(W), ramp(H)
    px = m.load()
    for y in range(H):
        fy = min(ry[y], ry[H - 1 - y])
        for x in range(W):
            px[x, y] = min(fy, rx[x], rx[W - 1 - x])
    r, g, b, a = img.split()
    lum = Image.merge("RGB", (r, g, b)).convert("L")
    shadowish = lum.point(lambda v: 255 if v < 40 else 0)                  # the catcher's shadow is near-black
    shadowish = ImageChops.multiply(shadowish, a.point(lambda v: 255 if v < 235 else 0))   # ... and not opaque
    faded = ImageChops.multiply(a, m)
    return Image.merge("RGBA", (r, g, b, Image.composite(faded, a, shadowish)))

if __name__ == "__main__":
    density = int(sys.argv[sys.argv.index("--density") + 1]) if "--density" in sys.argv else 1
    print(json.dumps(pack(HERE, "stereonet", density, display="Mistereo", prep=fade_shadow)))
