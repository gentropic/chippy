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

if __name__ == "__main__":
    density = int(sys.argv[sys.argv.index("--density") + 1]) if "--density" in sys.argv else 1
    print(json.dumps(pack(HERE, "stereonet", density, display="Mistereo")))
