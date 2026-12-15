# Renders Mistereo's frames from the page's export (out/frames.json) with real materials (Cycles, transparent PNGs).
#   blender -b -P render_frames.py -- <outdir of the page export> [first] [last] [samples] [scale] [--only key,key]
# She is rigid parts, so the scene is built here once (in page units under a parent that maps page -> Blender metres)
# and each frame only sets transforms, the net's turn and which ink image the acetate carries.
# One PNG per unique frame (<key>.png, the key a hash of the frame's JSON, as ../agentkit/pack.py expects) in <out>/frames,
# plus <key>.fx.json (the Zzz, projected to sprite pixels). Resumable: frames already rendered are skipped.
import hashlib
import json
import math
import os
import sys
import time

import bmesh
import bpy
from bpy_extras.object_utils import world_to_camera_view
from mathutils import Matrix, Vector

argv = sys.argv[sys.argv.index("--") + 1:]
ONLY = None
if "--only" in argv:
    i = argv.index("--only"); ONLY = set(argv[i + 1].split(",")); del argv[i:i + 2]
OUT = os.path.abspath(argv[0])
FIRST = int(argv[1]) if len(argv) > 1 else 0
LAST = int(argv[2]) if len(argv) > 2 else 10 ** 9
SAMPLES = int(argv[3]) if len(argv) > 3 else 64
SCALE = int(argv[4]) if len(argv) > 4 else 2
doc = json.load(open(os.path.join(OUT, "frames.json"), encoding="utf-8"))
D = doc["dims"]
FRAMES = os.path.join(OUT, "frames"); os.makedirs(FRAMES, exist_ok=True)

S = 1 / 1200                                                         # page units -> metres (12 units = 1 cm: she's 10 cm)
C = Matrix(((1, 0, 0, 0), (0, 0, -1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))  # page axes (y up, z to the viewer) -> Blender (z up)
K0 = Matrix.Scale(S, 4) @ C

# ---------------- scene ----------------
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"
sc.cycles.device = "CPU"
sc.cycles.samples = SAMPLES
sc.cycles.use_denoising = True
sc.cycles.max_bounces = 12
sc.cycles.transmission_bounces = 8
sc.render.film_transparent = True
sc.cycles.film_transparent_glass = True          # the acetate shows what's behind it, not the world
sc.cycles.film_transparent_roughness = 0.1
FW, FH = doc["size"]
sc.render.resolution_x, sc.render.resolution_y = FW * SCALE, FH * SCALE
sc.view_settings.view_transform = "AgX"
sc.view_settings.look = "AgX - Medium High Contrast"
sc.view_settings.exposure = float(os.environ.get("SN_EXPOSURE", "-0.7"))   # the white net keeps its shading
col = bpy.context.collection


def empty(name, parent=None):
    o = bpy.data.objects.new(name, None); col.objects.link(o)
    if parent: o.parent = parent
    return o


def mesh_obj(name, bm, mats, parent):
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free()
    for m in mats: me.materials.append(m)
    for p in me.polygons: p.use_smooth = False
    o = bpy.data.objects.new(name, me); col.objects.link(o); o.parent = parent
    return o


def node(nt, kind, **inputs):
    n = nt.nodes.new(kind)
    for k, v in inputs.items():
        if k in n.inputs: n.inputs[k].default_value = v
        else: setattr(n, k, v)
    return n


def new_mat(name):
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; return m, nt, nt.nodes["Principled BSDF"]


def mul_rgb(nt, a, b):
    """Multiply two colours (the Mix node's colour sockets, by identifier: its float/vector/colour sockets share names)."""
    n = nt.nodes.new("ShaderNodeMix"); n.data_type = "RGBA"; n.blend_type = "MULTIPLY"; n.inputs["Factor"].default_value = 1.0
    sock = {s.identifier: s for s in n.inputs}
    nt.links.new(a, sock["A_Color"]); nt.links.new(b, sock["B_Color"])
    return [o for o in n.outputs if o.identifier == "Result_Color"][0]


def obj_coords(nt):
    return nt.nodes.new("ShaderNodeTexCoord").outputs["Object"]


# ---------------- materials ----------------
def hardboard_face():
    """Pressed hardboard (Masonite / Eucatex), the smooth face: deep warm brown, a fibre mottle, fine dark flecks, a soft sheen."""
    m, nt, p = new_mat("hardboard"); L = nt.links; co = obj_coords(nt)
    mott = node(nt, "ShaderNodeTexNoise", **{"Scale": 0.35, "Detail": 6.0, "Roughness": 0.55}); L.new(co, mott.inputs["Vector"])
    ramp = node(nt, "ShaderNodeValToRGB"); L.new(mott.outputs["Fac"], ramp.inputs["Fac"])
    ramp.color_ramp.elements[0].position, ramp.color_ramp.elements[1].position = 0.35, 0.68
    ramp.color_ramp.elements[0].color = (0.016, 0.0075, 0.0035, 1); ramp.color_ramp.elements[1].color = (0.042, 0.021, 0.0095, 1)
    fleck = node(nt, "ShaderNodeTexNoise", **{"Scale": 9.0, "Detail": 2.0}); L.new(co, fleck.inputs["Vector"])
    fr = node(nt, "ShaderNodeMapRange", **{"From Min": 0.62, "From Max": 0.75, "To Min": 1.0, "To Max": 0.55}); L.new(fleck.outputs["Fac"], fr.inputs["Value"])
    L.new(mul_rgb(nt, ramp.outputs["Color"], fr.outputs["Result"]), p.inputs["Base Color"])
    rr = node(nt, "ShaderNodeMapRange", **{"To Min": 0.3, "To Max": 0.46}); L.new(mott.outputs["Fac"], rr.inputs["Value"]); L.new(rr.outputs["Result"], p.inputs["Roughness"])
    p.inputs["Specular IOR Level"].default_value = 0.45
    grain = node(nt, "ShaderNodeTexNoise", **{"Scale": 4.0, "Detail": 10.0, "Roughness": 0.7}); L.new(co, grain.inputs["Vector"])
    bm = node(nt, "ShaderNodeBump", **{"Strength": 0.08, "Distance": 0.05}); L.new(grain.outputs["Fac"], bm.inputs["Height"]); L.new(bm.outputs["Normal"], p.inputs["Normal"])
    return m


def hardboard_back():
    """The rough back: the screen-mesh pattern pressed into it, a duller lighter brown."""
    m, nt, p = new_mat("hardboard-back"); L = nt.links; co = obj_coords(nt)
    p.inputs["Base Color"].default_value = (0.09, 0.05, 0.024, 1); p.inputs["Roughness"].default_value = 0.85
    wx = node(nt, "ShaderNodeTexWave", wave_type="BANDS", bands_direction="X", **{"Scale": 0.75, "Distortion": 1.5})
    wy = node(nt, "ShaderNodeTexWave", wave_type="BANDS", bands_direction="Y", **{"Scale": 0.75, "Distortion": 1.5})
    for w in (wx, wy): L.new(co, w.inputs["Vector"])
    add = node(nt, "ShaderNodeMath", operation="MULTIPLY"); L.new(wx.outputs["Fac"], add.inputs[0]); L.new(wy.outputs["Fac"], add.inputs[1])
    bm = node(nt, "ShaderNodeBump", **{"Strength": 0.35, "Distance": 0.2}); L.new(add.outputs["Value"], bm.inputs["Height"]); L.new(bm.outputs["Normal"], p.inputs["Normal"])
    return m


def hardboard_edge():
    """The cut edge: compressed fibres, lighter and matte, a coarse grain."""
    m, nt, p = new_mat("hardboard-edge"); L = nt.links; co = obj_coords(nt)
    n = node(nt, "ShaderNodeTexNoise", **{"Scale": 2.2, "Detail": 12.0, "Roughness": 0.75}); L.new(co, n.inputs["Vector"])
    ramp = node(nt, "ShaderNodeValToRGB"); L.new(n.outputs["Fac"], ramp.inputs["Fac"])
    ramp.color_ramp.elements[0].color = (0.045, 0.024, 0.011, 1); ramp.color_ramp.elements[1].color = (0.1, 0.058, 0.028, 1)
    L.new(ramp.outputs["Color"], p.inputs["Base Color"]); p.inputs["Roughness"].default_value = 0.9
    bm = node(nt, "ShaderNodeBump", **{"Strength": 0.4, "Distance": 0.15}); L.new(n.outputs["Fac"], bm.inputs["Height"]); L.new(bm.outputs["Normal"], p.inputs["Normal"])
    return m


def printed_net():
    """The net printed on card: the page's net image times a paper fibre, matte with a faint sheen."""
    m, nt, p = new_mat("net"); L = nt.links
    tex = node(nt, "ShaderNodeTexImage"); tex.image = bpy.data.images.load(os.path.join(OUT, "net.png")); tex.interpolation = "Cubic"
    uv = nt.nodes.new("ShaderNodeTexCoord").outputs["UV"]; L.new(uv, tex.inputs["Vector"])
    fib = node(nt, "ShaderNodeTexNoise", **{"Scale": 6.0, "Detail": 8.0}); L.new(obj_coords(nt), fib.inputs["Vector"])
    fr = node(nt, "ShaderNodeMapRange", **{"To Min": 0.93, "To Max": 1.0}); L.new(fib.outputs["Fac"], fr.inputs["Value"])
    L.new(mul_rgb(nt, tex.outputs["Color"], fr.outputs["Result"]), p.inputs["Base Color"])
    p.inputs["Roughness"].default_value = 0.72; p.inputs["Sheen Weight"].default_value = 0.15
    bm = node(nt, "ShaderNodeBump", **{"Strength": 0.05, "Distance": 0.05}); L.new(fib.outputs["Fac"], bm.inputs["Height"]); L.new(bm.outputs["Normal"], p.inputs["Normal"])
    return m


def card():
    m, nt, p = new_mat("card"); p.inputs["Base Color"].default_value = (0.82, 0.8, 0.74, 1); p.inputs["Roughness"].default_value = 0.8
    return m


def acetate():
    """Clear acetate: thin plastic, a little smudged (roughness noise), refracting slightly."""
    m, nt, p = new_mat("acetate"); L = nt.links
    p.inputs["Base Color"].default_value = (0.98, 0.99, 1.0, 1); p.inputs["Transmission Weight"].default_value = 1.0; p.inputs["IOR"].default_value = 1.49
    n = node(nt, "ShaderNodeTexNoise", **{"Scale": 0.6, "Detail": 4.0}); L.new(obj_coords(nt), n.inputs["Vector"])
    rr = node(nt, "ShaderNodeMapRange", **{"From Min": 0.45, "From Max": 0.75, "To Min": 0.015, "To Max": 0.09}); L.new(n.outputs["Fac"], rr.inputs["Value"]); L.new(rr.outputs["Result"], p.inputs["Roughness"])
    return m


def grease_ink():
    """Grease pencil on the acetate: the page's ink image, waxy, standing a little proud of the plastic."""
    m, nt, p = new_mat("ink"); L = nt.links
    tex = node(nt, "ShaderNodeTexImage"); tex.interpolation = "Cubic"; tex.name = "inkimg"
    L.new(nt.nodes.new("ShaderNodeTexCoord").outputs["UV"], tex.inputs["Vector"])
    L.new(tex.outputs["Color"], p.inputs["Base Color"]); L.new(tex.outputs["Alpha"], p.inputs["Alpha"])
    p.inputs["Roughness"].default_value = 0.38; p.inputs["Specular IOR Level"].default_value = 0.6
    bm = node(nt, "ShaderNodeBump", **{"Strength": 0.6, "Distance": 0.3}); L.new(tex.outputs["Alpha"], bm.inputs["Height"]); L.new(bm.outputs["Normal"], p.inputs["Normal"])
    return m, tex


def brass():
    """A brass thumbtack head: warm metal, slightly worn (roughness noise, faint scratches)."""
    m, nt, p = new_mat("brass"); L = nt.links; co = obj_coords(nt)
    p.inputs["Base Color"].default_value = (0.78, 0.53, 0.2, 1); p.inputs["Metallic"].default_value = 1.0
    n = node(nt, "ShaderNodeTexNoise", **{"Scale": 1.2, "Detail": 6.0}); L.new(co, n.inputs["Vector"])
    rr = node(nt, "ShaderNodeMapRange", **{"To Min": 0.16, "To Max": 0.34}); L.new(n.outputs["Fac"], rr.inputs["Value"]); L.new(rr.outputs["Result"], p.inputs["Roughness"])
    mp = node(nt, "ShaderNodeMapping"); mp.inputs["Scale"].default_value = (12, 0.6, 1); L.new(co, mp.inputs["Vector"])
    sc_ = node(nt, "ShaderNodeTexNoise", **{"Scale": 3.0, "Detail": 3.0}); L.new(mp.outputs["Vector"], sc_.inputs["Vector"])
    bm = node(nt, "ShaderNodeBump", **{"Strength": 0.05, "Distance": 0.05}); L.new(sc_.outputs["Fac"], bm.inputs["Height"]); L.new(bm.outputs["Normal"], p.inputs["Normal"])
    return m


M = {"face": hardboard_face(), "back": hardboard_back(), "edge": hardboard_edge(), "net": printed_net(), "card": card(),
     "acetate": acetate(), "brass": brass()}
M["ink"], INKNODE = grease_ink()

# ---------------- the model (page units, under the page -> Blender parent) ----------------
page = empty("page"); page.matrix_world = K0
worldE = empty("world", page); rootE = empty("root", worldE); boardE = empty("board", rootE)


def clipped(w, c):
    x = w / 2
    return [(-x + c, -x), (x - c, -x), (x, -x + c), (x, x - c), (x - c, x), (-x + c, x), (-x, x - c), (-x, -x + c)]


def prism(name, outline, z0, z1, mats, parent, bevel=0.0, uvsize=None):
    """A flat prism from an outline: material 0 on top (+z), 1 on the bottom, 2 on the sides; planar UVs on the faces."""
    bm = bmesh.new()
    bot = [bm.verts.new((x, y, z0)) for x, y in outline]; top = [bm.verts.new((x, y, z1)) for x, y in outline]
    ft = bm.faces.new(top); ft.material_index = 0
    fb = bm.faces.new(list(reversed(bot))); fb.material_index = 1
    n = len(outline)
    for i in range(n):
        f = bm.faces.new((bot[i], bot[(i + 1) % n], top[(i + 1) % n], top[i])); f.material_index = 2
    uvl = bm.loops.layers.uv.new()
    s = uvsize or max(abs(v) for xy in outline for v in xy) * 2
    for f in bm.faces:
        for l in f.loops: l[uvl].uv = (l.vert.co.x / s + 0.5, l.vert.co.y / s + 0.5)
    o = mesh_obj(name, bm, mats, parent)
    if bevel:
        b = o.modifiers.new("bevel", "BEVEL"); b.width = bevel; b.segments = 2; b.limit_method = "ANGLE"
    return o


def disc_geo(name, r, z0, z1, mats, parent, seg=128):
    pts = [(r * math.cos(2 * math.pi * i / seg), r * math.sin(2 * math.pi * i / seg)) for i in range(seg)]
    o = prism(name, pts, z0, z1, mats, parent, uvsize=2 * r)
    for p in o.data.polygons: p.use_smooth = p.material_index == 2
    return o


T = D["THICK"]
board = prism("board", clipped(D["BOARD"], D["CLIP"]), -T / 2, T / 2, [M["face"], M["back"], M["edge"]], boardE, bevel=0.4)
discE = empty("disc", boardE); discE.location = (0, 0, D["discZ"])
disc_geo("netcard", D["NETR"] * 1.04, -0.25, 0.25, [M["net"], M["card"], M["card"]], discE)
screen = prism("acetate", clipped(D["SCREEN"], D["CLIP"] * D["SCREEN"] / D["BOARD"]), D["screenZ"] - 0.15, D["screenZ"] + 0.15, [M["acetate"]] * 3, boardE)
inkp = bmesh.new(); s2 = D["SCREEN"] / 2; z = D["screenZ"] + 0.18
vs = [inkp.verts.new(v) for v in ((-s2, -s2, z), (s2, -s2, z), (s2, s2, z), (-s2, s2, z))]; f = inkp.faces.new(vs)
uvl = inkp.loops.layers.uv.new()
for l, uv in zip(f.loops, ((0, 0), (1, 0), (1, 1), (0, 1))): l[uvl].uv = uv
mesh_obj("ink", inkp, [M["ink"]], boardE)
tackE = empty("tack", boardE); tackE.location = (0, 0, D["screenZ"] + 0.15)
disc_geo("tackhead", 5.8, 0.2, 1.3, [M["brass"]] * 3, tackE, seg=64)
bpy.ops.mesh.primitive_uv_sphere_add(radius=5.6, segments=48, ring_count=16); dome = bpy.context.object
dome.scale = (1, 1, 0.14); dome.location = (0, 0, 1.3); dome.parent = tackE; dome.data.materials.append(M["brass"])
bpy.ops.object.shade_smooth()

# the desk: a shadow catcher
bpy.ops.mesh.primitive_plane_add(size=1); floor = bpy.context.object
floor.matrix_world = K0 @ Matrix.Translation((0, 0, 0)) @ Matrix.Rotation(-math.pi / 2, 4, "X") @ Matrix.Scale(2000, 4)
floor.is_shadow_catcher = True

# ---------------- camera and studio ----------------
cam_d = bpy.data.cameras.new("cam"); camo = bpy.data.objects.new("cam", cam_d); col.objects.link(camo); sc.camera = camo
cpos, ctgt = K0 @ Vector(doc["camera"]["pos"]), K0 @ Vector(doc["camera"]["target"])
camo.location = cpos; camo.rotation_euler = (ctgt - cpos).to_track_quat("-Z", "Y").to_euler()
cam_d.sensor_fit = "VERTICAL"; cam_d.angle_y = math.radians(doc["camera"]["fov"]); cam_d.clip_start = 0.005; cam_d.clip_end = 10

w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True; wn = w.node_tree
env = wn.nodes.new("ShaderNodeTexEnvironment")
env.image = bpy.data.images.load(os.path.join(os.path.dirname(bpy.app.binary_path), f"{bpy.app.version[0]}.{bpy.app.version[1]}",
                                              "datafiles", "studiolights", "world", "studio.exr"))
wmap = wn.nodes.new("ShaderNodeMapping"); wmap.inputs["Rotation"].default_value = (0, 0, math.radians(float(os.environ.get("SN_WORLD_ROT", "180"))))
wn.links.new(wn.nodes.new("ShaderNodeTexCoord").outputs["Generated"], wmap.inputs["Vector"]); wn.links.new(wmap.outputs["Vector"], env.inputs["Vector"])
wn.links.new(env.outputs["Color"], wn.nodes["Background"].inputs["Color"]); wn.nodes["Background"].inputs["Strength"].default_value = 0.5
tgt = K0 @ Vector((0, 60, 0))
for name, off, size, energy, colr in (("key", (-0.22, -0.18, 0.3), 0.12, 9.0, (1.0, 0.95, 0.88)), ("rim", (0.2, 0.3, 0.18), 0.1, 1.5, (0.9, 0.95, 1.0))):
    Ld = bpy.data.lights.new(name, "AREA"); Ld.size = size; Ld.energy = energy; Ld.color = colr
    Ld.use_shadow = name == "key"   # the rim only lights her edge; its shadow would fall toward the camera
    o = bpy.data.objects.new(name, Ld); col.objects.link(o); o.location = tgt + Vector(off); o.visible_camera = False
    o.rotation_euler = (tgt - o.location).to_track_quat("-Z", "Y").to_euler()

# the acetate's sheen: a long thin strip light placed where the acetate mirrors it into the camera (a little off-centre), so
# its reflection lies across the screen as a soft diagonal band; seen only in reflections
def strip_light():
    setup(doc["frames"][0]); bpy.context.view_layer.update()
    Mw = boardE.matrix_world; c = Mw.translation.copy(); n = (Mw.to_3x3() @ Vector((0, 0, 1))).normalized()
    up = (Mw.to_3x3() @ Vector((0, 1, 0))).normalized(); right = (Mw.to_3x3() @ Vector((1, 0, 0))).normalized()
    v = (camo.location - c).normalized(); r = 2 * v.dot(n) * n - v   # the view direction mirrored about the board's normal
    mirror = c + r * 0.35                                            # in front of her: the camera sees it in the acetate
    Ld = bpy.data.lights.new("strip", "AREA"); Ld.shape = "RECTANGLE"; Ld.size = 0.3; Ld.size_y = 0.012; Ld.energy = 2.0; Ld.use_shadow = False
    o = bpy.data.objects.new("strip", Ld); col.objects.link(o)
    o.location = mirror + up * 0.06 - right * 0.04   # off-centre: the band crosses the screen, not the tack
    o.rotation_euler = (c - o.location).to_track_quat("-Z", "Y").to_euler(); o.rotation_euler.rotate_axis("Z", 0.6)   # tilted: a diagonal band
    o.visible_camera = False; o.visible_diffuse = False   # only seen in reflections


# ---------------- per frame ----------------
images = {}


def setup(f):
    gs = max(0.001, f["gs"])
    worldE.matrix_basis = Matrix.Scale(gs, 4)
    rootE.matrix_basis = Matrix.Translation(f["t"]) @ Matrix.Rotation(f["yaw"], 4, "Y") @ Matrix.Rotation(f["roll"], 4, "Z")
    s = 1 + f["sq"] * 0.12; lean = f["lean"]
    boardE.matrix_basis = (Matrix.Translation((0, D["BOARD"] / 2 * math.cos(lean) / s, -D["BOARD"] / 2 * math.sin(lean)))
                           @ Matrix.Rotation(-lean, 4, "X") @ Matrix.Diagonal((s, 1 / s, 1, 1)))
    discE.matrix_basis = Matrix.Translation((0, 0, D["discZ"])) @ Matrix.Rotation(f["net"], 4, "Z")
    h = f["ink"]
    if h not in images:
        images[h] = bpy.data.images.load(os.path.join(OUT, f"ink-{h}.png"))
    INKNODE.image = images[h]
    for o in col.objects:
        if o.type == "MESH" and o is not floor: o.hide_render = f["gs"] <= 0.01
    bpy.context.view_layer.update()
    # the Zzz: 2D effects for pack.py, in 1x sprite pixels
    fx2d = []
    for e in f["fx"]:
        p = worldE.matrix_world @ Vector(e["c"]); v = world_to_camera_view(sc, camo, p)
        dist = (camo.location - p).length; px_per_m = FH / (2 * dist * math.tan(cam_d.angle_y / 2))
        fx2d.append([e["kind"], round(v.x * FW, 1), round((1 - v.y) * FH, 1), round(e["size"] * S * px_per_m, 1), e["a"]])
    return fx2d


strip_light()
frames = doc["frames"]; last = min(LAST, len(frames) - 1); t0 = time.time(); done = 0
for k in range(FIRST, last + 1):
    key = hashlib.sha1(json.dumps(frames[k], sort_keys=True).encode()).hexdigest()[:16]
    if ONLY and key not in ONLY and str(k) not in ONLY: continue
    png = os.path.join(FRAMES, f"{key}.png")
    if os.path.exists(png) and not ONLY: continue
    fx2d = setup(frames[k])
    sc.render.filepath = png
    bpy.ops.render.render(write_still=True)
    json.dump(fx2d, open(os.path.join(FRAMES, f"{key}.fx.json"), "w"))
    done += 1
    if done % 10 == 0 or k == last:
        el = time.time() - t0; print(f"[render] {k}/{last} done={done} {el / done:.2f}s/frame", flush=True)
print("[render] finished", FIRST, last, "rendered", done)
