# /// script
# requires-python = ">=3.11"
# ///
"""Build the release downloads into out/release/:

  chippy-win64.zip   the player (chippy.exe, chippyc.exe), vglive.exe, snlive.exe and scope.exe, samples, the skill, README.txt
  <character>.zip    each character pack built in the repo: <character>/ with its .pak sprites, manifests and sounds;
                     Mistereo's also carries her live renderer's data (sn-studio.env, sn-anims.bin, sn-ink.pak); Chip's the
                     analyser's Munsell table and rendered housing

  uv run release.py [character ...]     (default: every character that has a built pack)

The programs are built fresh into out/release/build (player\\build.cmd with OUT set; the live renderers' own build.cmd),
so a running chippy.exe doesn't get in the way. Needs the MSVC build tools.
"""
import os
import pathlib
import shutil
import subprocess
import sys
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent
OUT = ROOT / "out" / "release"
CHARACTERS = ["chip", "variogram", "stereonet"]
LIVE_DATA = {"stereonet": ["sn-studio.env", "sn-anims.bin", "sn-ink.pak"]}   # from stereonet/live/bake.py and bake_anims.py
EXTRA = {"chip": [("chip/analyser/munsell.lut", "munsell.lut")] +   # the analyser scope: its Munsell table and rendered housing
         [(f"chip/analyser/housing/{n}", f"housing/{n}") for n in ("housing_up.png", "housing_down.png", "housing_led.png", "glass.png")]}


def run(cmd, **kw):
    print(">", " ".join(map(str, cmd)))
    subprocess.run(cmd, check=True, **kw)


def build():
    b = OUT / "build"
    b.mkdir(parents=True, exist_ok=True)
    run(["cmd", "/c", str(ROOT / "player" / "build.cmd")], env={**os.environ, "OUT": str(b)})
    run(["cmd", "/c", str(ROOT / "variogram" / "live" / "build.cmd")])
    run(["cmd", "/c", str(ROOT / "stereonet" / "live" / "build.cmd")])
    run(["cmd", "/c", str(ROOT / "chip" / "analyser" / "build.cmd")])
    return [b / "chippy.exe", b / "chippyc.exe", ROOT / "variogram" / "live" / "out" / "vglive.exe", ROOT / "stereonet" / "live" / "out" / "snlive.exe",
            ROOT / "chip" / "analyser" / "out" / "scope.exe"]


def zip_tree(path, entries):
    """entries: (source file, name in the zip)"""
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for src, name in entries:
            # .pak sprites are PNGs already: store them
            z.write(src, name, compress_type=zipfile.ZIP_STORED if src.suffix in (".pak", ".png") else zipfile.ZIP_DEFLATED)
    print(f"{path.name}: {len(entries)} files, {path.stat().st_size / 1e6:.1f} MB")


def player_zip(exes):
    e = [(x, x.name) for x in exes]
    e += [(ROOT / "LICENSE", "LICENSE"), (ROOT / "player" / "release-README.txt", "README.txt"),
          (ROOT / "skill" / "chippy" / "SKILL.md", "skill/chippy/SKILL.md")]
    e += [(f, f"samples/{f.name}") for f in sorted((ROOT / "variogram" / "live" / "samples").glob("*.csv"))]
    zip_tree(OUT / "chippy-win64.zip", e)


def character_zip(name):
    src = ROOT / name / "out"
    e = [(f, f"{name}/{f.name}") for f in sorted(src.glob(f"{name}*.pak")) + sorted(src.glob(f"{name}*.txt"))]
    e += [(f, f"{name}/sounds/{f.name}") for f in sorted((src / "sounds").glob("*.wav"))]
    for d in LIVE_DATA.get(name, []):
        f = ROOT / name / "live" / "out" / d
        if not f.exists():
            sys.exit(f"{f} is missing: run {name}/live/bake.py and bake_anims.py first")
        e.append((f, f"{name}/{d}"))
    for src_rel, dst in EXTRA.get(name, []):
        e.append((ROOT / src_rel, f"{name}/{dst}"))
    zip_tree(OUT / f"{name}.zip", e)


if __name__ == "__main__":
    chars = sys.argv[1:] or [c for c in CHARACTERS if (ROOT / c / "out" / f"{c}.txt").exists()]
    OUT.mkdir(parents=True, exist_ok=True)
    player_zip(build())
    for c in chars:
        character_zip(c)
