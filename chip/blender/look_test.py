# Chip in Blender: look development. Imports a pose exported from the page (out/chip-rest.glb), swaps the
# preview materials for real ones by name, lights him with a studio HDRI + soft areas, renders one still.
#   blender -b -P look_test.py -- <in.glb> <out.png> <steel: polished|satin>
import math
import os
import sys

import bpy
from mathutils import Vector

argv = sys.argv[sys.argv.index("--") + 1:]
GLB, OUT, STEEL = os.path.abspath(argv[0]), os.path.abspath(argv[1]), (argv[2] if len(argv) > 2 else "polished")
S = 0.05   # page units -> metres

bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"; sc.cycles.device = "CPU"; sc.cycles.samples = 160; sc.cycles.use_denoising = True
sc.render.film_transparent = True
sc.render.resolution_x, sc.render.resolution_y = 760, 760
sc.view_settings.view_transform = "AgX"; sc.view_settings.look = "AgX - Medium High Contrast"

bpy.ops.import_scene.gltf(filepath=GLB)
for o in list(sc.objects):
    if o.type in ("LIGHT", "CAMERA"): bpy.data.objects.remove(o)
root = bpy.data.objects.new("root", None); sc.collection.objects.link(root)
for o in sc.objects:
    if o.parent is None and o is not root: o.parent = root
root.scale = (S, S, S)

def srgb(h):
    c = [int(h[i:i + 2], 16) / 255 for i in (1, 3, 5)]
    return tuple(v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in c)
def new_mat(name):
    m = bpy.data.materials.new(name); m.use_nodes = True; return m, m.node_tree, m.node_tree.nodes["Principled BSDF"]
def link(nt, a, b): nt.links.new(a, b)
def objcoord(nt):
    tc = nt.nodes.new("ShaderNodeTexCoord"); return tc.outputs["Object"]

def steel(kind):
    m, nt, p = new_mat("steel-" + kind)
    p.inputs["Metallic"].default_value = 1.0
    p.inputs["Base Color"].default_value = (0.72, 0.73, 0.75, 1)
    # roughness that varies a little (forging, handling)
    nz = nt.nodes.new("ShaderNodeTexNoise"); nz.inputs["Scale"].default_value = 0.35; link(nt, objcoord(nt), nz.inputs["Vector"])
    mr = nt.nodes.new("ShaderNodeMapRange"); link(nt, nz.outputs["Fac"], mr.inputs["Value"])
    lo, hi = (0.07, 0.17) if kind == "polished" else (0.22, 0.36)
    mr.inputs["To Min"].default_value, mr.inputs["To Max"].default_value = lo, hi; link(nt, mr.outputs["Result"], p.inputs["Roughness"])
    if kind == "satin":   # brushed: fine streaks along the head's length (object x), anisotropic sheen
        mp = nt.nodes.new("ShaderNodeMapping"); mp.inputs["Scale"].default_value = (0.6, 40, 40); link(nt, objcoord(nt), mp.inputs["Vector"])
        st = nt.nodes.new("ShaderNodeTexNoise"); st.inputs["Scale"].default_value = 3.0; st.inputs["Detail"].default_value = 6; link(nt, mp.outputs["Vector"], st.inputs["Vector"])
        bm = nt.nodes.new("ShaderNodeBump"); bm.inputs["Strength"].default_value = 0.08; link(nt, st.outputs["Fac"], bm.inputs["Height"]); link(nt, bm.outputs["Normal"], p.inputs["Normal"])
        p.inputs["Anisotropic"].default_value = 0.5
    return m

def vinyl():   # the moulded blue grip: satin vinyl with small oval dimples in a regular staggered pattern
    m, nt, p = new_mat("grip")
    p.inputs["Base Color"].default_value = (*srgb("#2a3f94"), 1)
    p.inputs["Roughness"].default_value = 0.48
    p.inputs["Coat Weight"].default_value = 0.25; p.inputs["Coat Roughness"].default_value = 0.35
    # coordinates wrapped round the handle: u = angle x radius, v = height. The glTF importer turns the page's y-up into
    # Blender's z-up, so in the object's own coordinates the handle runs along z
    sep = nt.nodes.new("ShaderNodeSeparateXYZ"); link(nt, objcoord(nt), sep.inputs["Vector"])
    ang = nt.nodes.new("ShaderNodeMath"); ang.operation = "ARCTAN2"; link(nt, sep.outputs["Y"], ang.inputs[0]); link(nt, sep.outputs["X"], ang.inputs[1])
    u = nt.nodes.new("ShaderNodeMath"); u.operation = "MULTIPLY"; u.inputs[1].default_value = 4.4; link(nt, ang.outputs["Value"], u.inputs[0])
    v = nt.nodes.new("ShaderNodeMath"); v.operation = "MULTIPLY"; v.inputs[1].default_value = 0.6; link(nt, sep.outputs["Z"], v.inputs[0])   # < 1: ovals stretched along the handle
    # a square grid on the diagonals (u+v, u-v) = staggered rows; Voronoi with no randomness = exact cell centres
    a_ = nt.nodes.new("ShaderNodeMath"); a_.operation = "ADD"; link(nt, u.outputs["Value"], a_.inputs[0]); link(nt, v.outputs["Value"], a_.inputs[1])
    b_ = nt.nodes.new("ShaderNodeMath"); b_.operation = "SUBTRACT"; link(nt, u.outputs["Value"], b_.inputs[0]); link(nt, v.outputs["Value"], b_.inputs[1])
    cmb = nt.nodes.new("ShaderNodeCombineXYZ"); link(nt, a_.outputs["Value"], cmb.inputs["X"]); link(nt, b_.outputs["Value"], cmb.inputs["Y"])
    vo = nt.nodes.new("ShaderNodeTexVoronoi"); vo.voronoi_dimensions = "2D"; vo.inputs["Scale"].default_value = 0.42; vo.inputs["Randomness"].default_value = 0.0
    link(nt, cmb.outputs["Vector"], vo.inputs["Vector"])
    mr = nt.nodes.new("ShaderNodeMapRange"); mr.inputs["From Min"].default_value = 0.0; mr.inputs["From Max"].default_value = 0.3
    link(nt, vo.outputs["Distance"], mr.inputs["Value"])
    bm = nt.nodes.new("ShaderNodeBump"); bm.inputs["Strength"].default_value = 0.7; bm.inputs["Distance"].default_value = 0.3
    link(nt, mr.outputs["Result"], bm.inputs["Height"]); link(nt, bm.outputs["Normal"], p.inputs["Normal"])
    return m

def enamel(name, color, rough):
    m, nt, p = new_mat(name); p.inputs["Base Color"].default_value = (*color, 1); p.inputs["Roughness"].default_value = rough
    p.inputs["Coat Weight"].default_value = 0.4; p.inputs["Coat Roughness"].default_value = 0.08; return m

def stone():   # the outcrop: the page's dipping strata (vertex colours) as gritty sandstone: grain, pits, mottling
    m, nt, p = new_mat("rock")
    ca = nt.nodes.new("ShaderNodeVertexColor")
    mott = nt.nodes.new("ShaderNodeTexNoise"); mott.inputs["Scale"].default_value = 0.25; mott.inputs["Detail"].default_value = 4; link(nt, objcoord(nt), mott.inputs["Vector"])
    mul = nt.nodes.new("ShaderNodeMix"); mul.data_type = "RGBA"; mul.blend_type = "MULTIPLY"; mul.inputs["Factor"].default_value = 0.35
    link(nt, ca.outputs["Color"], mul.inputs["A"]); link(nt, mott.outputs["Color"], mul.inputs["B"]); link(nt, mul.outputs["Result"], p.inputs["Base Color"])
    p.inputs["Roughness"].default_value = 0.95
    grit = nt.nodes.new("ShaderNodeTexNoise"); grit.inputs["Scale"].default_value = 3.5; grit.inputs["Detail"].default_value = 12; grit.inputs["Roughness"].default_value = 0.7
    link(nt, objcoord(nt), grit.inputs["Vector"])
    pits = nt.nodes.new("ShaderNodeTexVoronoi"); pits.inputs["Scale"].default_value = 0.6; link(nt, objcoord(nt), pits.inputs["Vector"])
    add = nt.nodes.new("ShaderNodeMath"); add.operation = "ADD"; link(nt, grit.outputs["Fac"], add.inputs[0]); link(nt, pits.outputs["Distance"], add.inputs[1])
    bm = nt.nodes.new("ShaderNodeBump"); bm.inputs["Strength"].default_value = 1.0; bm.inputs["Distance"].default_value = 0.5
    link(nt, add.outputs["Value"], bm.inputs["Height"]); link(nt, bm.outputs["Normal"], p.inputs["Normal"])
    return m

MAT = {"steel": steel(STEEL), "chrome": steel("polished"), "lid": steel("satin"), "grip": vinyl(),
       "white": enamel("eye", srgb("#f4f2ec"), 0.25), "black": enamel("pupil", srgb("#0c0c10"), 0.2), "rock": stone()}
unmatched = set()
for o in sc.objects:
    if o.type != "MESH": continue
    for slot in o.material_slots:
        base = slot.material.name.split(".")[0] if slot.material else ""
        if base in MAT: slot.material = MAT[base]
        else: unmatched.add(base)
    for poly in o.data.polygons: poly.use_smooth = True
print("unmatched materials:", unmatched)

# light: a studio HDRI (Blender's bundled one: reflections are what make steel read), plus a soft key and a rim
w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True; nt = w.node_tree
env = nt.nodes.new("ShaderNodeTexEnvironment")
env.image = bpy.data.images.load(os.path.join(os.path.dirname(bpy.app.binary_path), f"{bpy.app.version[0]}.{bpy.app.version[1]}", "datafiles", "studiolights", "world", "studio.exr"))
nt.links.new(env.outputs["Color"], nt.nodes["Background"].inputs["Color"]); nt.nodes["Background"].inputs["Strength"].default_value = 0.9
T = Vector((0.15, 0, 2.0))
def area(name, loc, size, energy, col):
    L = bpy.data.lights.new(name, "AREA"); L.size = size; L.energy = energy; L.color = col
    o = bpy.data.objects.new(name, L); o.location = loc; sc.collection.objects.link(o); o.rotation_euler = (T - o.location).to_track_quat("-Z", "Y").to_euler()
area("key", T + Vector((-4, -5, 5)), 4, 700, (1.0, 0.96, 0.9))
area("rim", T + Vector((3, 5, 3)), 3, 600, (0.9, 0.95, 1.0))
cam = bpy.data.cameras.new("cam"); cam.lens = 85
co = bpy.data.objects.new("cam", cam); sc.collection.objects.link(co); sc.camera = co
co.location = T + Vector((2.2, -17.5, 2.8)); co.rotation_euler = (T - co.location).to_track_quat("-Z", "Y").to_euler()
sc.render.filepath = OUT
bpy.ops.render.render(write_still=True)
print("rendered", OUT)
