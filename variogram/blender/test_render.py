# Mr Variogram in Blender: a look-development render of the rest pose (soft clay, à la savannahxyz's style:
# smooth rounded forms, matte with gentle highlights, a little light through the material, soft lighting).
#   blender -b -P test_render.py -- out.png [pose]
# Units: the page's (x right, y up, z toward the viewer), scaled by S into Blender's metres (x right, -y toward the viewer, z up).
import math
import sys

import bpy
from mathutils import Vector

S = 0.05
argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
OUT = argv[0] if argv else "//variogram-blender-test.png"
POSE = argv[1] if len(argv) > 1 else "rest"

# ---------------- the variogram (same as the page) ----------------
NUG, SILL, RNG = 3.0, 70.0, 45.0
def gamma(h):
    r = h / RNG
    return NUG + (SILL - NUG) * (1.5 * r - 0.5 * r ** 3 if r < 1 else 1.0)
def B(x, y, z=0.0):      # page units -> Blender
    return Vector((x * S, -z * S, y * S))
def vn(x, seed=0.0):     # smooth 1D value noise in [-1, 1] (hand-made unevenness, very gentle)
    i = math.floor(x); f = x - i; f = f * f * (3 - 2 * f)
    h = lambda k: (math.sin((k + seed) * 127.1) * 43758.5453) % 1.0 * 2 - 1
    return h(i) + (h(i + 1) - h(i)) * f

# ---------------- scene ----------------
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"
sc.cycles.device = "CPU"
sc.cycles.samples = 128
sc.cycles.use_denoising = True
sc.render.film_transparent = True
sc.render.resolution_x, sc.render.resolution_y = 1000, 760
sc.view_settings.view_transform = "AgX"
sc.view_settings.look = "AgX - Medium High Contrast"

def clay(name, color, sss=0.25, rough=0.55, bump=0.06):
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; p = nt.nodes["Principled BSDF"]
    p.inputs["Base Color"].default_value = (*color, 1)
    p.inputs["Roughness"].default_value = rough
    p.inputs["Subsurface Weight"].default_value = sss
    p.inputs["Subsurface Radius"].default_value = (1.0, 0.45, 0.3)
    p.inputs["Subsurface Scale"].default_value = 0.08
    p.inputs["Specular IOR Level"].default_value = 0.35
    if bump:   # a faint clay skin: soft, low-frequency, nothing crusty
        tex = nt.nodes.new("ShaderNodeTexNoise"); tex.inputs["Scale"].default_value = 6.0; tex.inputs["Detail"].default_value = 2.0
        bm = nt.nodes.new("ShaderNodeBump"); bm.inputs["Strength"].default_value = bump; bm.inputs["Distance"].default_value = 0.02
        nt.links.new(tex.outputs["Fac"], bm.inputs["Height"]); nt.links.new(bm.outputs["Normal"], p.inputs["Normal"])
    return m

def srgb(h):   # '#rrggbb' -> linear
    c = [int(h[i:i + 2], 16) / 255 for i in (1, 3, 5)]
    return tuple(v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in c)

M_BODY = clay("body", srgb("#e8603f"))
M_DOT = clay("dot", srgb("#3f7ee0"), sss=0.2)
M_WHITE = clay("eye", srgb("#f7f3ec"), sss=0.1, rough=0.45, bump=0.02)
M_BLACK = clay("pupil", srgb("#1b1719"), sss=0.0, rough=0.35, bump=0.0)
M_BROW = clay("brow", srgb("#3a2a26"), sss=0.05, rough=0.6, bump=0.02)

def smooth(obj):
    for p in obj.data.polygons: p.use_smooth = True

def ball(name, centre, radii, mat):
    bpy.ops.mesh.primitive_uv_sphere_add(segments=48, ring_count=24, location=centre)
    o = bpy.context.object; o.name = name; o.scale = radii; o.data.materials.append(mat); smooth(o); return o

def tube(name, pts, radius, mat, radii=None, res=8):
    cu = bpy.data.curves.new(name, "CURVE"); cu.dimensions = "3D"; cu.bevel_depth = radius; cu.bevel_resolution = res
    sp = cu.splines.new("NURBS"); sp.points.add(len(pts) - 1); sp.use_endpoint_u = True; sp.order_u = 4
    for i, p in enumerate(pts):
        sp.points[i].co = (p.x, p.y, p.z, 1); sp.points[i].radius = radii[i] if radii else 1.0
    o = bpy.data.objects.new(name, cu); bpy.context.collection.objects.link(o); cu.materials.append(mat)
    for end in (pts[0], pts[-1]):   # rounded ends
        ball(name + "-cap", end, (radius * (radii[0] if radii else 1),) * 3, mat)
    return o

# ---------------- Mr Variogram ----------------
N, LEN, R = 60, 1.9, 2.6
pts, rad = [], []
for i in range(N):
    u = i / (N - 1); h = RNG * LEN * u
    pts.append(B(h + 0.25 * vn(u * 6, 1.3), gamma(h) + 0.3 * vn(u * 5, 4.1), 0.4 * vn(u * 4, 7.7)))   # a hand-made line, barely
    rad.append(1 + 0.05 * vn(u * 7, 2.2))
tube("line", pts, R * S, M_BODY, rad)

# eyes perched on the line's shoulder: matte white, black oval pupils
EH = 0.82 * RNG; ex, ey = EH, gamma(EH) + R + 5.8
look = {"rest": (0.0, 0.0), "dot": (-0.35, -0.45)}[POSE]
for side in (-1, 1):
    c = B(ex + side * 4.6, ey, 0)
    ball(f"eye{side}", c, (5.2 * S, 5.2 * S, 6.2 * S), M_WHITE)
    yaw, pitch = look[0] + side * -0.06, look[1]
    d = Vector((math.sin(yaw) * math.cos(pitch), -math.cos(yaw) * math.cos(pitch), math.sin(pitch)))
    pc = c + Vector((d.x * 5.2 * S * 0.93, d.y * 5.2 * S * 0.93, d.z * 6.2 * S * 0.93))
    p = ball(f"pupil{side}", pc, (2.3 * S, 1.0 * S, 3.0 * S), M_BLACK)
    p.rotation_euler = (pitch * 0.8, 0, -yaw)
    # brow: a short soft arc above each eye
    bx, by = ex + side * 4.6, ey + 8.6
    tube(f"brow{side}", [B(bx - 3.0, by - 0.4, 2), B(bx, by + 1.0, 2.4), B(bx + 3.0, by - 0.4, 2)], 0.85 * S, M_BROW)

# the dots: data around the model
for i, (h, d) in enumerate(zip([10, 21, 33, 58, 74], [-11, 9, -10, -14, -7])):
    ball(f"dot{i}", B(h, gamma(h) + d, 6), (3.3 * S,) * 3, M_DOT)

# ---------------- light + camera ----------------
def area(name, loc, size, energy, color, target):
    L = bpy.data.lights.new(name, "AREA"); L.size = size; L.energy = energy; L.color = color
    o = bpy.data.objects.new(name, L); o.location = loc; bpy.context.collection.objects.link(o)
    o.rotation_euler = (target - o.location).to_track_quat("-Z", "Y").to_euler(); return o
T = B(42, 46)
area("key", T + Vector((-3.5, -5.5, 4.5)), 5.0, 900, (1.0, 0.95, 0.88), T)
area("fill", T + Vector((5.5, -4.0, 1.0)), 6.0, 300, (0.85, 0.9, 1.0), T)
area("rim", T + Vector((1.0, 4.5, 4.0)), 4.0, 500, (1.0, 0.9, 0.95), T)
w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True
w.node_tree.nodes["Background"].inputs["Color"].default_value = (0.75, 0.72, 0.8, 1); w.node_tree.nodes["Background"].inputs["Strength"].default_value = 0.35

cam = bpy.data.cameras.new("cam"); cam.lens = 85
co = bpy.data.objects.new("cam", cam); bpy.context.collection.objects.link(co); sc.camera = co
co.location = T + Vector((0, -15.5, 1.6)); co.rotation_euler = (T - co.location).to_track_quat("-Z", "Y").to_euler()

sc.render.filepath = OUT
bpy.ops.render.render(write_still=True)
print("rendered", OUT)
