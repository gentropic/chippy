# /// script
# requires-python = ">=3.10"
# dependencies = ["pillow"]
# ///
"""Packs Mr Variogram for chippy.exe (out/variogram.bmp + .txt) with the shared packer, ../agentkit/pack.py.
Run:  uv run pack.py [--density 2]
"""
import json
import pathlib
import sys

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "agentkit"))
from pack import pack  # noqa: E402

if __name__ == "__main__":
    density = int(sys.argv[sys.argv.index("--density") + 1]) if "--density" in sys.argv else 1
    print(json.dumps(pack(HERE, "variogram", density, display="Mr Variogram")))
