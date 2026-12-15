# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow", "numpy"]
# ///
"""Fits vglive's look parameters to the Cycles rest frame: renders shots with --set, measures the mean linear
colour of the body, eye whites and dots (masks from the Cycles frame, which the live geometry matches pixel for
pixel) and does a coordinate search on the log-colour error. Prints the best settings.

  uv run tune.py [rounds]
"""
import os
import subprocess
import sys
import tempfile

import numpy as np

import compare

EXE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "out", "vglive.exe")
SHOT = os.path.join(tempfile.gettempdir(), "vg-tune.bmp")
REF = compare.rest_frame()
M = compare.masks(REF)
TARGET = compare.stats(REF, M)
TSPREAD = compare.spread(REF, M)
START = {"exposure": 0.562, "key": 1.856, "fill": 0.749, "rim": 3.662, "amb": 0.453, "sat": 1.289, "contrast": 1.27, "wrap": 0.791,
         "sss": 0.55, "spec": 0.35, "sheen": 0.25, "ao": 1.0}
LIMITS = {"exposure": (0.2, 3), "key": (0.5, 8), "fill": (0, 4), "rim": (0, 5), "amb": (0, 2), "sat": (0.6, 2.5), "contrast": (0.6, 2),
          "wrap": (0, 1), "sss": (0, 1.5), "spec": (0, 3), "sheen": (0, 1.5), "ao": (0, 2)}


def err(p):
    subprocess.run([EXE, "--shot", SHOT] + [f"{k}={v:.4f}" for k, v in p.items()], check=True)
    im = compare.read_bmp(SHOT)
    s, sp = compare.stats(im, M), compare.spread(im, M)
    e = 0.0
    for k, w in (("body", 2.0), ("white", 1.0), ("dot", 1.0)):
        e += w * float(np.sum((np.log(np.array(s[k]) + 0.01) - np.log(np.array(TARGET[k]) + 0.01)) ** 2))
        e += w * 1.5 * float(np.sum((np.log(np.array(sp[k]) + 0.01) - np.log(np.array(TSPREAD[k]) + 0.01)) ** 2))
    return e, sp


def main():
    rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 4
    p = dict(START)
    best, s = err(p)
    step = {k: 0.25 for k in p}   # relative step
    print("start", round(best, 4), s, "target", TSPREAD)
    for r in range(rounds):
        for k in p:
            for sgn in (1, -1):
                q = dict(p)
                lo, hi = LIMITS[k]
                q[k] = min(hi, max(lo, p[k] * (1 + sgn * step[k]) if p[k] else step[k]))
                e, s2 = err(q)
                if e < best:
                    best, p, s = e, q, s2
                    break
            else:
                step[k] *= 0.5
        print(f"round {r + 1}: err {best:.4f}", {k: round(v, 3) for k, v in p.items()}, s)
    print("best:", " ".join(f"{k}={v:.3f}" for k, v in p.items()))


if __name__ == "__main__":
    main()
