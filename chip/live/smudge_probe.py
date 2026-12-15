# Which part of the steel makes the head's smudges in Cycles? Renders Chip's rest frame with the steel as is, without its
# roughness noise, without its brushing bump, and without both (the same staging as blender/render_frames.py).
#   blender -b -P smudge_probe.py -- <outdir>
import json
import math
import os
import sys

import bpy
from mathutils import Vector

HERE = os.path.dirname(os.path.abspath(__file__))
CHIP = os.path.dirname(HERE)
sys.path.insert(0, os.path.join(CHIP, "blender"))
import materials  # noqa: E402

OUT = os.path.abspath(sys.argv[sys.argv.index("--") + 1])
os.makedirs(OUT, exist_ok=True)
doc = json.load(open(os.path.join(CHIP, "out", "frames.json"), encoding="utf-8"))
rest = next(a for a in doc["anims"] if a["name"] == "RestPose")
key = doc["frames"][rest["frames"][0]]["key"]
S = 0.05
gl = lambda v: Vector((v[0], -v[2], v[1]))
B = lambda v: gl(v) * S

bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"; sc.cycles.device = "CPU"; sc.cycles.samples = 64; sc.cycles.use_denoising = True
sc.render.film_transparent = True
FW, FH = doc["size"]
sc.render.resolution_x, sc.render.resolution_y = FW * 2, FH * 2
sc.view_settings.view_transform = "AgX"; sc.view_settings.look = "AgX - Medium High Contrast"
LIB = materials.library("between")
root = bpy.data.objects.new("root", None); sc.collection.objects.link(root); root.scale = (S, S, S)
for p in (f"{key}.glb", "slab.glb", "knob.glb"):
    before = set(sc.objects)
    bpy.ops.import_scene.gltf(filepath=os.path.join(CHIP, "out", "glb", p))
    new = [o for o in sc.objects if o not in before]
    for o in [o for o in new if o.type in ("LIGHT", "CAMERA")]:
        new.remove(o); bpy.data.objects.remove(o)
    materials.remap(new, LIB)
    for o in new:
        if o.parent is None: o.parent = root
cam_d = doc["camera"]; T = B(cam_d["target"])
materials.studio(sc, T)
cam = bpy.data.cameras.new("cam"); cam.sensor_fit = "VERTICAL"; cam.angle = math.radians(cam_d["fov"])
camo = bpy.data.objects.new("cam", cam); sc.collection.objects.link(camo); sc.camera = camo
camo.location = B(cam_d["pos"]); camo.rotation_euler = (T - camo.location).to_track_quat("-Z", "Y").to_euler()

steel = LIB["steel"]; nt = steel.node_tree; p = nt.nodes["Principled BSDF"]
rough_link = next(l for l in nt.links if l.to_socket == p.inputs["Roughness"])
bump_link = next(l for l in nt.links if l.to_socket == p.inputs["Normal"])
rough_from, bump_from = rough_link.from_socket, bump_link.from_socket


def render(name, rough_noise, bump):
    for l in list(nt.links):
        if l.to_socket in (p.inputs["Roughness"], p.inputs["Normal"]): nt.links.remove(l)
    if rough_noise: nt.links.new(rough_from, p.inputs["Roughness"])
    else: p.inputs["Roughness"].default_value = 0.185
    if bump: nt.links.new(bump_from, p.inputs["Normal"])
    sc.render.filepath = os.path.join(OUT, name + ".png")
    bpy.ops.render.render(write_still=True)
    print("[probe]", name, flush=True)


render("as-is", True, True)
render("no-rough-noise", False, True)
render("no-brushing", True, False)
render("neither", False, False)
