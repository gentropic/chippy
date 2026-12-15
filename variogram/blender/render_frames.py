# Renders Mr Variogram's frames from the page's export (out/frames.json) in the soft-clay look (Cycles, transparent).
#   blender -b -P render_frames.py -- <frames.json> <outdir> [first] [last] [samples] [scale]
# One PNG per unique frame, named by a hash of its content (<key>.png), plus <key>.fx.json: the frame's 2D effects projected to sprite pixels,
# for pack.py to draw. Resumable: frames already rendered are skipped.
# Geometry arrives in page units (x right, y up, z toward the viewer); K maps it into Blender (metres, z up).
import json
import math
import os
import sys
import time

import hashlib

import bmesh
import bpy
from bpy_extras.object_utils import world_to_camera_view
from mathutils import Matrix, Quaternion, Vector

argv = sys.argv[sys.argv.index("--") + 1:]
SRC, OUTDIR = os.path.abspath(argv[0]), os.path.abspath(argv[1])   # absolute: Blender resolves relative render paths against the .blend
FIRST = int(argv[2]) if len(argv) > 2 else 0
LAST = int(argv[3]) if len(argv) > 3 else 10 ** 9
SAMPLES = int(argv[4]) if len(argv) > 4 else 32
SCALE = int(argv[5]) if len(argv) > 5 else 2
doc = json.load(open(SRC, encoding="utf-8"))
os.makedirs(OUTDIR, exist_ok=True)

S = 0.05
C = Matrix(((1, 0, 0, 0), (0, 0, -1, 0), (0, 1, 0, 0), (0, 0, 0, 1)))   # page axes -> Blender axes
K0 = Matrix.Scale(S, 4) @ C
def B(v):
    return K0 @ Vector(v)
def srgb(h):
    c = [int(h[i:i + 2], 16) / 255 for i in (1, 3, 5)]
    return tuple(v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in c)
def mix(a, b, t):
    return tuple(x + (y - x) * t for x, y in zip(a, b))

# ---------------- scene ----------------
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"
sc.cycles.device = "CPU"
sc.cycles.samples = SAMPLES
sc.cycles.use_denoising = True
sc.cycles.max_bounces = 6
sc.cycles.transparent_max_bounces = 32   # GetWizardy's ghosts overlap
sc.render.film_transparent = True
FW, FH = doc["size"]
sc.render.resolution_x, sc.render.resolution_y = FW * SCALE, FH * SCALE
sc.view_settings.view_transform = "AgX"
sc.view_settings.look = "AgX - Medium High Contrast"
col = bpy.context.collection

def clay(name, color, sss=0.25, rough=0.55, bump=0.06):
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; p = nt.nodes["Principled BSDF"]
    p.inputs["Base Color"].default_value = (*color, 1)
    p.inputs["Roughness"].default_value = rough
    p.inputs["Subsurface Weight"].default_value = sss
    p.inputs["Subsurface Radius"].default_value = (1.0, 0.45, 0.3)
    p.inputs["Subsurface Scale"].default_value = 0.08
    p.inputs["Specular IOR Level"].default_value = 0.35
    if bump:
        tex = nt.nodes.new("ShaderNodeTexNoise"); tex.inputs["Scale"].default_value = 6.0; tex.inputs["Detail"].default_value = 2.0
        bm = nt.nodes.new("ShaderNodeBump"); bm.inputs["Strength"].default_value = bump; bm.inputs["Distance"].default_value = 0.02
        nt.links.new(tex.outputs["Fac"], bm.inputs["Height"]); nt.links.new(bm.outputs["Normal"], p.inputs["Normal"])
    return m
def set_color(m, rgb):
    m.node_tree.nodes["Principled BSDF"].inputs["Base Color"].default_value = (*rgb, 1)

COL = {k: srgb(v) for k, v in doc["colors"].items()}
M = {"body": clay("body", COL["body"]), "dot": clay("dot", COL["dot"], sss=0.2), "white": clay("white", COL["white"], sss=0.1, rough=0.45, bump=0.02),
     "black": clay("black", COL["black"], sss=0.0, rough=0.35, bump=0.0), "brow": clay("brow", COL["brow"], sss=0.05, rough=0.6, bump=0.02),
     "pad": clay("pad", COL["pad"], sss=0.1), "ink": clay("ink", COL["ink"], sss=0.05), "dyn": clay("dyn", COL["dyn"]), "plane": clay("plane", COL["plane"], sss=0.1),
     "ell": clay("ell", srgb("#7a6fd8")), "fuse": clay("fuse", srgb("#4a3a30"), sss=0.0)}
HEAT = [clay(f"heat{i}", srgb(h)) for i, h in enumerate(["#2b5fbf", "#3f9fd0", "#6cc56a", "#f0c63a", "#e8603f"])]
ROS = [clay(f"ros{i}", srgb(h)) for i, h in enumerate(["#e8603f", "#f0c63a", "#3f7ee0", "#6cc56a"])]

def smooth(o):
    for p in o.data.polygons: p.use_smooth = True
def mesh_obj(name, build, mat, parent=None):
    me = bpy.data.meshes.new(name); bm = bmesh.new(); build(bm); bm.to_mesh(me); bm.free()
    o = bpy.data.objects.new(name, me); col.objects.link(o); me.materials.append(mat); smooth(o)
    if parent: o.parent = parent
    return o
sphere = lambda bm: bmesh.ops.create_uvsphere(bm, u_segments=40, v_segments=20, radius=1.0)
def hemisphere(bm):   # the upper half (page +y) of a sphere of radius 1.08: an eyelid
    bmesh.ops.create_uvsphere(bm, u_segments=40, v_segments=20, radius=1.08)
    bmesh.ops.delete(bm, geom=[v for v in bm.verts if v.co.y < -1e-4], context="VERTS")
def box(sx, sy, sz):
    return lambda bm: bmesh.ops.create_cube(bm, size=1.0, matrix=Matrix.Diagonal((sx, sy, sz, 1)))
def hash3(x, y, z):
    s = math.sin(x * 127.1 + y * 311.7 + z * 74.7) * 43758.5453
    return s - math.floor(s)
def bevel(o, w=0.25):
    m = o.modifiers.new("bevel", "BEVEL"); m.width = w; m.segments = 3; m.limit_method = "NONE"

# the line: a poly spline through the page's points, round bevel, rounded ends
cu = bpy.data.curves.new("line", "CURVE"); cu.dimensions = "3D"; cu.bevel_resolution = 6
sp = cu.splines.new("POLY"); NL = len(doc["frames"][0]["line"]["pts"]); sp.points.add(NL - 1); sp.use_smooth = True
line = bpy.data.objects.new("line", cu); col.objects.link(line); cu.materials.append(M["body"])
caps = [mesh_obj(f"cap{i}", sphere, M["body"]) for i in range(2)]
eyes = [mesh_obj(f"eye{i}", sphere, M["white"]) for i in range(2)]
pupils = [mesh_obj(f"pupil{i}", sphere, M["black"]) for i in range(2)]
lids = [mesh_obj(f"lid{i}", hemisphere, M["body"]) for i in range(2)]
brows = []
for i in range(2):
    bc = bpy.data.curves.new(f"brow{i}", "CURVE"); bc.dimensions = "3D"; bc.bevel_resolution = 4; bc.use_fill_caps = True
    bs = bc.splines.new("NURBS"); bs.points.add(2); bs.use_endpoint_u = True; bs.order_u = 3
    o = bpy.data.objects.new(f"brow{i}", bc); col.objects.link(o); bc.materials.append(M["brow"]); brows.append(o)
dots = [mesh_obj(f"dot{i}", sphere, M["dot"]) for i in range(5)]
def nugget_geo(seed):   # a lumpy gold nugget (pure nugget: the dots turn into these)
    def build(bm):
        bmesh.ops.create_icosphere(bm, subdivisions=3, radius=1.0)
        for v in bm.verts:
            n = v.co.normalized(); k = 1 + 0.22 * (hash3(round(n.x * 2.2 + seed, 1), round(n.y * 2.2, 1), round(n.z * 2.2, 1)) - 0.5) + 0.1 * math.sin(n.x * 4 + n.z * 3 + seed)
            v.co = n * k * 1.15
    return build
M["gold"] = clay("gold", COL["gold"], sss=0.1, rough=0.32, bump=0.15)
nuggets = [mesh_obj(f"nugget{i}", nugget_geo(i * 3.1), M["gold"]) for i in range(5)]
line_lumps = None

# props, built in page-local units under an empty each (the empty carries K and the prop's transform)
def empty(name):
    e = bpy.data.objects.new(name, None); col.objects.link(e); return e
props = {k: empty(k) for k in ("ell", "pad", "map", "plane", "ros", "blk", "dyn")}
ell = mesh_obj("ell-ring", lambda bm: None, M["ell"], props["ell"])
bpy.data.objects.remove(ell)
bpy.ops.mesh.primitive_torus_add(major_radius=1.0, minor_radius=0.035, major_segments=96, minor_segments=12)
ell = bpy.context.object; ell.data.materials.append(M["ell"]); smooth(ell); ell.parent = props["ell"]
ell.matrix_parent_inverse = Matrix.Identity(4)   # the torus already lies in its local xy = the page's xy plane
pad_board = mesh_obj("pad-board", box(24, 1.2, 17), M["pad"], props["pad"]); bevel(pad_board, 0.4)
pad_lines = []
for i in range(5):
    o = mesh_obj(f"pad-ink{i}", box(16, 0.6, 0.8), M["ink"], props["pad"]); o.location = (-1, 0.9, -5 + i * 2.6); pad_lines.append(o); bevel(o, 0.2)
for i in range(25):
    o = mesh_obj(f"map{i}", box(4, 4, 1.6), HEAT[int(hash3(i, 2, 5) * 5)], props["map"]); o.location = ((i % 5 - 2) * 4.3, (i // 5 - 2) * 4.3, 0); bevel(o, 0.35)
def plane_geo(bm):   # a folded paper plane, nose along +z (page-local)
    vs = [bm.verts.new(v) for v in ((0, 0, 6), (-5.5, 0.4, -4), (0, 0, -4), (5.5, 0.4, -4), (0, -1.8, -4))]
    for f in ((0, 1, 2), (0, 2, 3), (0, 2, 4)): bm.faces.new([vs[i] for i in f])
plane = mesh_obj("plane-paper", plane_geo, M["plane"], props["plane"])
sol = plane.modifiers.new("solid", "SOLIDIFY"); sol.thickness = 0.25
for i in range(8):
    L = 8 + 9 * hash3(i, 7, 1)
    o = mesh_obj(f"ros{i}", sphere, ROS[i % 4], props["ros"]); o.scale = (1.6, L / 2 + 1.6, 1.6)
    o.location = (math.cos(i * math.pi / 4) * L / 2, math.sin(i * math.pi / 4) * L / 2, 0); o.rotation_euler = (0, 0, i * math.pi / 4 - math.pi / 2)
blks = []
for i in range(48):
    o = mesh_obj(f"blk{i}", box(3.8, 3.8, 3.8), HEAT[int(hash3(i, 4, 9) * 5)], props["blk"]); bevel(o, 0.3)
    o.location = ((i % 4 - 1.5) * 4, (i // 16) * 4 + 2, ((i // 4) % 4 - 1.5) * 4); blks.append(o)
bpy.ops.mesh.primitive_cylinder_add(vertices=32, radius=2, depth=12); dyn = bpy.context.object; dyn.data.materials.append(M["dyn"]); smooth(dyn)
dyn.parent = props["dyn"]; dyn.matrix_parent_inverse = Matrix.Identity(4); dyn.rotation_euler = (-math.pi / 2, 0, 0)   # cylinder axis (local z) -> page y
fuse = mesh_obj("fuse", sphere, M["fuse"], props["dyn"]); fuse.scale = (0.4, 2.5, 0.4); fuse.location = (0.5, 7.8, 0)

# GetWizardy's realisations: ghost copies of the line, eyes and brows (no lids), all sharing translucent materials
def ghost(name, src):
    m = src.copy(); m.name = name; return m
GM = {k: ghost(f"ghost-{k}", M[k]) for k in ("body", "white", "black", "brow")}
def set_alpha(a):
    for m in GM.values(): m.node_tree.nodes["Principled BSDF"].inputs["Alpha"].default_value = a
NG = 4
ghosts = []
for g in range(NG):
    gc = bpy.data.curves.new(f"gline{g}", "CURVE"); gc.dimensions = "3D"; gc.bevel_resolution = 5
    gsp = gc.splines.new("POLY"); gsp.points.add(NL - 1); gsp.use_smooth = True
    gl = bpy.data.objects.new(f"gline{g}", gc); col.objects.link(gl); gc.materials.append(GM["body"])
    gb = []
    for i in range(2):
        bc = bpy.data.curves.new(f"gbrow{g}{i}", "CURVE"); bc.dimensions = "3D"; bc.bevel_resolution = 4; bc.use_fill_caps = True
        bs = bc.splines.new("NURBS"); bs.points.add(2); bs.use_endpoint_u = True; bs.order_u = 3
        o = bpy.data.objects.new(f"gbrow{g}{i}", bc); col.objects.link(o); bc.materials.append(GM["brow"]); gb.append(o)
    ghosts.append({"line": gl, "sp": gsp, "caps": [mesh_obj(f"gcap{g}{i}", sphere, GM["body"]) for i in range(2)],
                   "eyes": [mesh_obj(f"geye{g}{i}", sphere, GM["white"]) for i in range(2)],
                   "pupils": [mesh_obj(f"gpupil{g}{i}", sphere, GM["black"]) for i in range(2)], "brows": gb})
def ghost_objs(g):
    return [g["line"], *g["caps"], *g["eyes"], *g["pupils"], *g["brows"]]

# GetArtsy's painted surface: a grid slab behind him, vertex colours + alpha computed per frame (same field as the page's artAt)
ART = doc["art"]; AX, AY = ART["nx"], ART["ny"]
ART_PAL = [srgb(h) for h in ART["pal"]]
def art_build(bm):
    vs = [[bm.verts.new((0, 0, 0)) for i in range(AX)] for j in range(AY)]
    for j in range(AY - 1):
        for i in range(AX - 1): bm.faces.new((vs[j][i], vs[j + 1][i], vs[j + 1][i + 1], vs[j][i + 1]))
M["art"] = clay("art", (1, 1, 1), sss=0.1, rough=0.6, bump=0.08)
_nt = M["art"].node_tree; _at = _nt.nodes.new("ShaderNodeAttribute"); _at.attribute_name = "Col"
_nt.links.new(_at.outputs["Color"], _nt.nodes["Principled BSDF"].inputs["Base Color"]); _nt.links.new(_at.outputs["Alpha"], _nt.nodes["Principled BSDF"].inputs["Alpha"])
art = mesh_obj("art", art_build, M["art"])
art.data.color_attributes.new("Col", "FLOAT_COLOR", "POINT")
def smst(e0, e1, x):
    t = min(1, max(0, (x - e0) / (e1 - e0))); return t * t * (3 - 2 * t)
def art_at(x, y, bloom):
    a = ws = vs = 0.0
    for i, (sx, sy, v, d) in enumerate(ART["seeds"]):
        dx, dy = x - sx, y - sy; dist = math.hypot(dx, dy); th = math.atan2(dy, dx)
        R = ART["R"] * smst(0, 1, min(1, max(0, (bloom - d) / (1 - 0.44)))) * (1 + 0.1 * math.sin(5 * th + i * 1.7) + 0.06 * math.sin(9 * th - i))
        a = max(a, min(1, max(0, (R - dist) / ART["edge"]))); w = math.exp(-((dist / ART["kw"]) ** 2)) + 1e-4; ws += w; vs += w * v
    return vs / ws, a
def art_color(v):
    x = min(1, max(0, v)) * (len(ART_PAL) - 1); i = min(len(ART_PAL) - 2, int(x)); return mix(ART_PAL[i], ART_PAL[i + 1], x - i)

# ---------------- lights + camera (the page's export camera) ----------------
cam_d = doc["camera"]; T = B(cam_d["target"])
def area(name, loc, size, energy, colr):
    L = bpy.data.lights.new(name, "AREA"); L.size = size; L.energy = energy; L.color = colr
    o = bpy.data.objects.new(name, L); o.location = loc; col.objects.link(o)
    o.rotation_euler = (T - o.location).to_track_quat("-Z", "Y").to_euler()
area("key", T + Vector((-3.5, -5.5, 4.5)), 5.0, 900, (1.0, 0.95, 0.88))
area("fill", T + Vector((5.5, -4.0, 1.0)), 6.0, 300, (0.85, 0.9, 1.0))
area("rim", T + Vector((1.0, 4.5, 4.0)), 4.0, 500, (1.0, 0.9, 0.95))
w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True
w.node_tree.nodes["Background"].inputs["Color"].default_value = (0.75, 0.72, 0.8, 1); w.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.35
cam = bpy.data.cameras.new("cam"); cam.sensor_fit = "VERTICAL"; cam.angle = math.radians(cam_d["fov"])
camo = bpy.data.objects.new("cam", cam); col.objects.link(camo); sc.camera = camo
camo.location = B(cam_d["pos"]); camo.rotation_euler = (T - camo.location).to_track_quat("-Z", "Y").to_euler()
cam_pos_page = Vector(cam_d["pos"])
px_per_unit_at = lambda c: FH / (2 * math.tan(math.radians(cam_d["fov"]) / 2) * (Vector(c) - cam_pos_page).length)   # sprite pixels per page unit

# ---------------- per frame ----------------
def TRS(pos, q=None, scl=(1, 1, 1)):
    m = Matrix.Translation(Vector(pos))
    if q is not None: m = m @ q.to_matrix().to_4x4()
    return m @ Matrix.Diagonal((*scl, 1))
def setup(f):
    gs = max(0.001, f["gs"]); K = K0 @ Matrix.Translation((30 * (1 - gs), 0, 0)) @ Matrix.Scale(gs, 4)
    vis = f["gs"] > 0.01
    # line
    ln = f["line"]; r = ln["rad"]
    for i, p in enumerate(ln["pts"]):
        v = K @ Vector(p); sp.points[i].co = (v.x, v.y, v.z, 1)
    cu.bevel_depth = r * S * gs
    set_color(M["body"], mix(COL["body"], COL["gold"], ln["gold"]))
    for c, p in zip(caps, (ln["pts"][0], ln["pts"][-1])): c.matrix_world = K @ TRS(p, None, (r, r, r))
    # eyes
    for i, e in enumerate(f["eyes"]):
        q = Quaternion((e["q"][3], e["q"][0], e["q"][1], e["q"][2])); Me = K @ TRS(e["c"], q, e["r"])
        eyes[i].matrix_world = Me
        lids[i].matrix_world = Me @ Matrix.Rotation(-math.pi / 2 + e["bl"] * math.pi * 0.98, 4, "X"); lids[i].hide_render = e["bl"] <= 0.02 or not vis
        y, p = e["yaw"], e["pitch"]; d = Vector((math.sin(y) * math.cos(p), math.sin(p), math.cos(y) * math.cos(p)))
        rr = e["r"]; local = Vector((d.x * rr[0] * 0.93, d.y * rr[1] * 0.93, d.z * rr[2] * 0.93))
        pos = q @ local + Vector(e["c"]); n = q @ Vector((d.x / rr[0], d.y / rr[1], d.z / rr[2])).normalized()
        pq = Vector((0, 0, 1)).rotation_difference(n)
        pupils[i].matrix_world = K @ TRS(pos, pq, (2.3 * e["ps"], 3.0 * e["ps"], 1.0)); pupils[i].hide_render = e["bl"] >= 0.55 or not vis
    for i, b in enumerate(f["brows"]):
        spl = brows[i].data.splines[0]
        for j, p in enumerate(b):
            v = K @ Vector(p); spl.points[j].co = (v.x, v.y, v.z, 1)
        brows[i].data.bevel_depth = 0.85 * S * gs
    for o in caps + eyes + brows + [line]: o.hide_render = not vis
    # dots
    set_color(M["dot"], mix(COL["dot"], COL["gold"], f["dots"][0]["gold"]))
    for i, d in enumerate(f["dots"]):
        g = d["gold"] > 0.5   # past halfway the ball is swapped for a nugget
        dots[i].matrix_world = nuggets[i].matrix_world = K @ TRS(d["c"], Quaternion((0.3, 1, 0.2), d.get("spin", 0)), (d["r"],) * 3)
        dots[i].hide_render = g or d["r"] <= 0.05 or not vis; nuggets[i].hide_render = not g or d["r"] <= 0.05 or not vis
    # props (same placement logic as the page)
    pr, PP = f["props"], doc["props"]
    def place(name, k, M_page):
        props[name].matrix_world = K @ M_page
        for ch in props[name].children_recursive: ch.hide_render = k <= 0.01 or not vis
    k, a = pr["ell"]; place("ell", k, TRS((40, 48, 2), Quaternion((0, 0, 1), a), (38 * k, 22 * k, 38 * k)))
    k, wv = pr["pad"]; place("pad", k, TRS(PP["pad"], Quaternion((1, 0, 0), 0.9), (max(0.001, k),) * 3))
    for i, o in enumerate(pad_lines):
        fr = min(1, max(0, wv * 5 - i)); o.scale = (max(0.001, fr), 1, 1); o.location.x = -1 - 8 * (1 - fr); o.hide_render = o.hide_render or fr <= 0
    k, yv = pr["map"]; place("map", k, TRS(Vector(PP["map"]) + Vector((0, -20 * (1 - yv), 0)), None, (max(0.001, k),) * 3))
    k, tt = pr["plane"]; tt = min(1, max(0, tt))
    P0, P1, P2, P3 = (Vector(v) for v in doc["plane"]); u = 1 - tt
    ppos = u ** 3 * P0 + 3 * u * u * tt * P1 + 3 * u * tt * tt * P2 + tt ** 3 * P3
    tan = (3 * u * u * (P1 - P0) + 6 * u * tt * (P2 - P1) + 3 * tt * tt * (P3 - P2)).normalized()
    place("plane", k, TRS(ppos, Vector((0, 0, 1)).rotation_difference(tan), (max(0.001, k),) * 3))
    k, a = pr["ros"]; place("ros", k, TRS(PP["ros"], Quaternion((0, 0, 1), a), (max(0.001, k),) * 3))
    k, kk = pr["blk"]; place("blk", k, TRS(PP["blk"], None, (max(0.001, k),) * 3))
    for i, o in enumerate(blks): o.hide_render = o.hide_render or i >= kk * 48
    k = pr["dyn"][0]; place("dyn", k, TRS(PP["dyn"], Quaternion((0, 0, 1), 0.4), (max(0.001, k),) * 3))
    # ghosts
    cl = f.get("clones", [])
    if cl: set_alpha(cl[0]["a"])
    for g, G in enumerate(ghosts):
        on = g < len(cl) and vis
        for o in ghost_objs(G): o.hide_render = not on
        if not on: continue
        c = cl[g]
        for i, p in enumerate(c["pts"]):
            v = K @ Vector(p); G["sp"].points[i].co = (v.x, v.y, v.z, 1)
        G["line"].data.bevel_depth = c["rad"] * S * gs
        for cp, p in zip(G["caps"], (c["pts"][0], c["pts"][-1])): cp.matrix_world = K @ TRS(p, None, (c["rad"],) * 3)
        for i, e in enumerate(c["eyes"]):
            q = Quaternion((e["q"][3], e["q"][0], e["q"][1], e["q"][2])); G["eyes"][i].matrix_world = K @ TRS(e["c"], q, e["r"])
            y, pp = e["yaw"], e["pitch"]; d = Vector((math.sin(y) * math.cos(pp), math.sin(pp), math.cos(y) * math.cos(pp)))
            rr = e["r"]; pos = q @ Vector((d.x * rr[0] * 0.93, d.y * rr[1] * 0.93, d.z * rr[2] * 0.93)) + Vector(e["c"])
            n = q @ Vector((d.x / rr[0], d.y / rr[1], d.z / rr[2])).normalized()
            G["pupils"][i].matrix_world = K @ TRS(pos, Vector((0, 0, 1)).rotation_difference(n), (2.3 * e["ps"], 3.0 * e["ps"], 1.0))
        for i, b in enumerate(c["brows"]):
            spl = G["brows"][i].data.splines[0]
            for j, p in enumerate(b):
                v = K @ Vector(p); spl.points[j].co = (v.x, v.y, v.z, 1)
            G["brows"][i].data.bevel_depth = 0.85 * S * gs
    # the painted surface
    ar = pr.get("art")
    art.hide_render = not ar or not vis
    if ar and vis:
        bloom, alpha = ar; me = art.data; ca = me.color_attributes["Col"].data
        for n, vtx in enumerate(me.vertices):
            j, i = divmod(n, AX)
            x = ART["x0"] + (ART["x1"] - ART["x0"]) * i / (AX - 1); y = ART["y1"] + (ART["y0"] - ART["y1"]) * j / (AY - 1)
            v, a = art_at(x, y, bloom)
            vtx.co = K @ Vector((x, y, ART["z"] + ART["relief"] * v * a))
            ca[n].color = (*art_color(v), a * alpha)
        me.update()
    # 2D effects: project to sprite pixels (top-left origin)
    fx2d = []
    for e in f["fx"]:
        v = world_to_camera_view(sc, camo, K @ Vector(e["c"]))
        fx2d.append([e["kind"], round(v.x * FW, 1), round((1 - v.y) * FH, 1), round(e["size"] * px_per_unit_at(e["c"]) * gs, 1), e["a"]])
    return fx2d

frames = doc["frames"]; last = min(LAST, len(frames) - 1); t0 = time.time(); done = 0
for k in range(FIRST, last + 1):
    key = hashlib.sha1(json.dumps(frames[k], sort_keys=True).encode()).hexdigest()[:16]   # by content: survives re-exports
    png = os.path.join(OUTDIR, f"{key}.png")
    if os.path.exists(png): continue
    fx2d = setup(frames[k])
    sc.render.filepath = png
    bpy.ops.render.render(write_still=True)
    json.dump(fx2d, open(os.path.join(OUTDIR, f"{key}.fx.json"), "w"))
    done += 1
    if done % 10 == 0 or k == last:
        el = time.time() - t0; print(f"[render] {k}/{last} done={done} {el / done:.2f}s/frame", flush=True)
print("[render] finished", FIRST, last)
