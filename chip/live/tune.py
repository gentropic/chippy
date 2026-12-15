# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow", "numpy"]
# ///
"""Fits the live renderer's Chip look (the c_* parameters) to his Cycles rest frame: mean colour and luminance spread of
grip, steel, eye whites and rock (masks from the Cycles frame). Coordinate search; prints the best settings.

  uv run tune.py [rounds]
"""
import os
import subprocess
import sys
import tempfile

import numpy as np

import compare

EXE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "variogram", "live", "out", "vglive.exe")
SHOT = os.path.join(tempfile.gettempdir(), "chip-tune.bmp")
REF = compare.rest_frame()
M = compare.masks(REF)
T = compare.stats(REF, M)
START = {"c_exposure": 1.298, "c_key": 1.475, "c_rim": 1.405, "c_env": 0.901, "c_spec": 4.0, "c_contrast": 1.02, "c_sat": 1.066,
         "c_shadow": 0.86, "c_envshadow": 0.5, "c_mottle": 0.769, "c_rockalb": 0.49, "c_rockspec": 0.1, "c_dspec": 0.143,
         "c_whitealb": 1.3, "c_rocksat": 0.7}
LIMITS = {"c_exposure": (0.1, 4), "c_key": (0, 10), "c_rim": (0, 10), "c_env": (0.05, 4), "c_contrast": (0.6, 2),
          "c_sat": (0.5, 2.5), "c_shadow": (0, 1), "c_envshadow": (0, 1), "c_mottle": (0, 1), "c_rockalb": (0.2, 2),
          "c_rockspec": (0, 0.2), "c_dspec": (0.1, 3), "c_whitealb": (0.5, 1.6), "c_spec": (0.1, 6),
          "c_rocksat": (0.2, 1.5)}


def err(p):
    subprocess.run([EXE, "--chip", "--shot", SHOT] + [f"{k}={v:.4f}" for k, v in p.items()], check=True)
    s = compare.stats(compare.read_bmp(SHOT), M)
    e = 0.0
    for k, w in (("grip", 1.0), ("steel", 1.5), ("white", 0.7), ("rock", 2.0)):
        a, b = np.array(s[k][:3]), np.array(T[k][:3])
        e += w * float(np.sum((np.log(a + 0.01) - np.log(b + 0.01)) ** 2))
        a, b = np.array(s[k][3]), np.array(T[k][3])
        e += w * 1.5 * float(np.sum((np.log(a + 0.01) - np.log(b + 0.01)) ** 2))
    return e, s


def main():
    rounds = int(sys.argv[1]) if len(sys.argv) > 1 else 6
    p = dict(START)
    best, s = err(p)
    step = {k: 0.2 for k in p}
    print("start", round(best, 4))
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
        print(f"round {r + 1}: err {best:.4f}", {k: round(v, 3) for k, v in p.items()})
    print("live  ", s)
    print("cycles", T)
    print("best:", " ".join(f"{k}={v:.3f}" for k, v in p.items()))


if __name__ == "__main__":
    main()
