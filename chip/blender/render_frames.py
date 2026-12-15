# Renders Chip's frames from the page's export: out/frames.json + out/glb/<key>.glb (one per unique frame) +
# out/glb/slab.glb, knob.glb (static). Real materials from materials.py, Cycles, transparent PNGs at SCALE x the
# sprite size: out/frames/<key>.png, plus <key>.fx.json (the 2D effects projected to sprite pixels, for pack.py).
#   blender -b -P render_frames.py -- <frames.json> <glbdir> <outdir> [first] [last] [samples] [scale]
# Resumable: frames already rendered are skipped.
import json
import math
import os
import sys
import time

import bpy
from bpy_extras.object_utils import world_to_camera_view
from mathutils import Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import materials  # noqa: E402

argv = sys.argv[sys.argv.index("--") + 1:]
SRC, GLBDIR, OUTDIR = (os.path.abspath(a) for a in argv[:3])
FIRST = int(argv[3]) if len(argv) > 3 else 0
LAST = int(argv[4]) if len(argv) > 4 else 10 ** 9
SAMPLES = int(argv[5]) if len(argv) > 5 else 48
SCALE = int(argv[6]) if len(argv) > 6 else 2
doc = json.load(open(SRC, encoding="utf-8"))
os.makedirs(OUTDIR, exist_ok=True)
S = 0.05
PIV, KNOB = Vector((6, -34, 0)), Vector((47, 6, 5))   # the page's world pivot (Show/Hide) and knob centre
gl = lambda v: Vector((v[0], -v[2], v[1]))           # the glTF importer's axis conversion (page y-up -> Blender z-up)
B = lambda v: gl(v) * S

bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"; sc.cycles.device = "CPU"; sc.cycles.samples = SAMPLES; sc.cycles.use_denoising = True
sc.render.film_transparent = True
FW, FH = doc["size"]
sc.render.resolution_x, sc.render.resolution_y = FW * SCALE, FH * SCALE
sc.view_settings.view_transform = "AgX"; sc.view_settings.look = "AgX - Medium High Contrast"
LIB = materials.library("between")

root = bpy.data.objects.new("root", None); sc.collection.objects.link(root); root.scale = (S, S, S)
worldE = bpy.data.objects.new("world", None); sc.collection.objects.link(worldE); worldE.parent = root   # carries Show/Hide's scale

def import_glb(path):
    before = set(sc.objects)
    bpy.ops.import_scene.gltf(filepath=path)
    new = [o for o in sc.objects if o not in before]
    for o in [o for o in new if o.type in ("LIGHT", "CAMERA")]:
        new.remove(o); bpy.data.objects.remove(o)
    materials.remap(new, LIB)
    return new

static = import_glb(os.path.join(GLBDIR, "slab.glb")) + import_glb(os.path.join(GLBDIR, "knob.glb"))
for o in static:
    if o.parent is None: o.parent = worldE
knob_root = next(o for o in static if o.parent is worldE and o.name.startswith("knob"))

cam_d = doc["camera"]; T = B(cam_d["target"])
materials.studio(sc, T)
cam = bpy.data.cameras.new("cam"); cam.sensor_fit = "VERTICAL"; cam.angle = math.radians(cam_d["fov"])
camo = bpy.data.objects.new("cam", cam); sc.collection.objects.link(camo); sc.camera = camo
camo.location = B(cam_d["pos"]); camo.rotation_euler = (T - camo.location).to_track_quat("-Z", "Y").to_euler()
cam_pos = Vector(cam_d["pos"])
px_per_unit = lambda c: FH / (2 * math.tan(math.radians(cam_d["fov"]) / 2) * (Vector(c) - cam_pos).length)

frames = doc["frames"]; last = min(LAST, len(frames) - 1); t0 = time.time(); done = 0
for k in range(FIRST, last + 1):
    f = frames[k]; png = os.path.join(OUTDIR, f"{f['key']}.png")
    if os.path.exists(png): continue
    gs = max(0.001, f.get("gs", 1.0))
    worldE.location = gl(PIV * (1 - gs)); worldE.scale = (gs, gs, gs)
    kn = f.get("knob", 1.0); knob_root.scale = (max(0.001, kn),) * 3
    knob_parts = set(knob_root.children_recursive) | {knob_root}
    for o in static: o.hide_render = gs <= 0.01 or (o in knob_parts and kn <= 0.01)   # hiding has to reach the meshes
    new = import_glb(os.path.join(GLBDIR, f"{f['key']}.glb"))
    for o in new:
        if o.parent is None: o.parent = root
    sc.render.filepath = png
    bpy.ops.render.render(write_still=True)
    fx2d = []
    for e in f["fx"]:
        v = world_to_camera_view(sc, camo, B(e["c"]))
        fx2d.append([e["kind"], round(v.x * FW, 1), round((1 - v.y) * FH, 1), round(e["size"] * px_per_unit(e["c"]), 1), e["a"]])
    json.dump(fx2d, open(os.path.join(OUTDIR, f"{f['key']}.fx.json"), "w"))
    for o in new: bpy.data.objects.remove(o, do_unlink=True)
    bpy.data.orphans_purge(do_recursive=True)
    done += 1
    if done % 10 == 0 or k == last:
        print(f"[render] {k}/{last} done={done} {(time.time() - t0) / done:.2f}s/frame", flush=True)
print("[render] finished", FIRST, last)
