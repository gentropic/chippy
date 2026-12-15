# Idle's Cycles material test: her status strip (a homage to the old scientific-software status bar she comes from) as a
# real desk object, and her as clay in its niche. Renders a few views to check the materials before anything is rigged.
#   blender -b -P material_test.py -- <face png (our redraw, idle-face-1024.png)> <outdir> [samples] [--only name,name]
# Units are metres, Blender's z up; the strip faces -y (the camera's side).
import bpy, bmesh, math, os, re, sys
import numpy as np
from mathutils import Matrix, Vector

argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
FACE, OUT = argv[0], argv[1]
SAMPLES = int(argv[2]) if len(argv) > 2 and argv[2].isdigit() else 192
ONLY = argv[argv.index("--only") + 1].split(",") if "--only" in argv else None
os.makedirs(OUT, exist_ok=True)
HERE = os.path.dirname(os.path.abspath(__file__))

# the "Idle." / "Busy." pixel lettering: the same grids as the model sheet page
page = open(os.path.join(HERE, "..", "index.html"), encoding="utf-8").read()
def grid(name):
    body = re.search(name + r"\s*=\s*\[(.*?)\];", page, re.S).group(1)
    return re.findall(r"'([.#]+)'", body)
IDLE_TXT, BUSY_TXT = grid("IDLE_TXT"), grid("BUSY_TXT")

# ---------------- scene ----------------
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"; sc.cycles.device = "CPU"
sc.cycles.samples = SAMPLES; sc.cycles.use_denoising = True; sc.cycles.max_bounces = 12
sc.render.film_transparent = True
sc.view_settings.view_transform = "AgX"; sc.view_settings.look = "AgX - Medium High Contrast"
sc.view_settings.exposure = -1.6
col = bpy.context.collection


def node(nt, kind, **inputs):
    n = nt.nodes.new(kind)
    for k, v in inputs.items():
        if k in n.inputs: n.inputs[k].default_value = v
        else: setattr(n, k, v)
    return n


def new_mat(name):
    m = bpy.data.materials.new(name); m.use_nodes = True
    nt = m.node_tree; return m, nt, nt.nodes["Principled BSDF"]


def srgb(h):
    c = [int(h[i:i + 2], 16) / 255 for i in (1, 3, 5)]
    return tuple(x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4 for x in c) + (1,)


# ---------------- materials ----------------
def powder_coat(name="powder", base=(0.52, 0.52, 0.5, 1)):
    """Powder-coated aluminium: a warm light grey, satin, with the fine orange-peel ripple of a baked powder finish."""
    m, nt, b = new_mat(name)
    b.inputs["Base Color"].default_value = base; b.inputs["Roughness"].default_value = 0.42
    b.inputs["Specular IOR Level"].default_value = 0.5
    tc = nt.nodes.new("ShaderNodeTexCoord").outputs["Object"]
    peel = node(nt, "ShaderNodeTexNoise", **{"Scale": 900.0, "Detail": 4.0, "Roughness": 0.55})
    nt.links.new(tc, peel.inputs["Vector"])
    bump = node(nt, "ShaderNodeBump", **{"Strength": 0.12, "Distance": 0.00005})
    nt.links.new(peel.outputs["Fac"], bump.inputs["Height"]); nt.links.new(bump.outputs["Normal"], b.inputs["Normal"])
    # a faint mottle in the colour (powder never lays down perfectly even)
    mot = node(nt, "ShaderNodeTexNoise", **{"Scale": 60.0, "Detail": 2.0})
    nt.links.new(tc, mot.inputs["Vector"])
    ramp = nt.nodes.new("ShaderNodeValToRGB")
    ramp.color_ramp.elements[0].color = tuple(c * 0.96 for c in base[:3]) + (1,); ramp.color_ramp.elements[1].color = tuple(min(1, c * 1.03) for c in base[:3]) + (1,)
    nt.links.new(mot.outputs["Fac"], ramp.inputs["Fac"]); nt.links.new(ramp.outputs["Color"], b.inputs["Base Color"])
    return m


def anodised(name, colr, rough=0.28):
    """Anodised aluminium: a metal with dyed colour and a fine brushed grain."""
    m, nt, b = new_mat(name)
    b.inputs["Base Color"].default_value = colr; b.inputs["Metallic"].default_value = 1.0; b.inputs["Roughness"].default_value = rough
    b.inputs["Anisotropic"].default_value = 0.5
    tc = nt.nodes.new("ShaderNodeTexCoord").outputs["Object"]
    mp = node(nt, "ShaderNodeMapping"); mp.inputs["Scale"].default_value = (40, 2500, 2500)   # brushed along x
    nt.links.new(tc, mp.inputs["Vector"])
    nz = node(nt, "ShaderNodeTexNoise", **{"Scale": 1.0, "Detail": 6.0})
    nt.links.new(mp.outputs["Vector"], nz.inputs["Vector"])
    bump = node(nt, "ShaderNodeBump", **{"Strength": 0.08, "Distance": 0.00003})
    nt.links.new(nz.outputs["Fac"], bump.inputs["Height"]); nt.links.new(bump.outputs["Normal"], b.inputs["Normal"])
    return m


def enamel(name, colr, rough=0.35):
    m, nt, b = new_mat(name)
    b.inputs["Base Color"].default_value = colr; b.inputs["Roughness"].default_value = rough
    b.inputs["Coat Weight"].default_value = 0.3; b.inputs["Coat Roughness"].default_value = 0.15
    return m


def clay(name, hexcol, rough=0.55, sss=0.12):
    """Modelling clay: slightly translucent, satin, with kneading unevenness in the colour and fingertip-scale texture."""
    m, nt, b = new_mat(name)
    b.inputs["Roughness"].default_value = rough
    b.inputs["Subsurface Weight"].default_value = sss; b.inputs["Subsurface Scale"].default_value = 0.002
    b.inputs["Subsurface Radius"].default_value = (1.0, 0.45, 0.15)
    b.inputs["Sheen Weight"].default_value = 0.25; b.inputs["Sheen Roughness"].default_value = 0.6
    tc = nt.nodes.new("ShaderNodeTexCoord").outputs["Object"]
    kn = node(nt, "ShaderNodeTexNoise", **{"Scale": 70.0, "Detail": 3.0}); nt.links.new(tc, kn.inputs["Vector"])
    ramp = nt.nodes.new("ShaderNodeValToRGB"); c = srgb(hexcol)
    ramp.color_ramp.elements[0].color = tuple(x * 0.88 for x in c[:3]) + (1,); ramp.color_ramp.elements[1].color = c
    nt.links.new(kn.outputs["Fac"], ramp.inputs["Fac"]); nt.links.new(ramp.outputs["Color"], b.inputs["Base Color"])
    fine = node(nt, "ShaderNodeTexNoise", **{"Scale": 320.0, "Detail": 8.0, "Roughness": 0.65}); nt.links.new(tc, fine.inputs["Vector"])
    b2 = node(nt, "ShaderNodeBump", **{"Strength": 0.4, "Distance": 0.00012})
    nt.links.new(fine.outputs["Fac"], b2.inputs["Height"]); nt.links.new(b2.outputs["Normal"], b.inputs["Normal"])
    return m


M = {"powder": powder_coat(), "green": anodised("green", srgb("#2FA84A"), 0.3), "dark": anodised("dark", (0.025, 0.022, 0.02, 1), 0.35),
     "field": enamel("field", srgb("#E9E6DC"), 0.45), "ink": enamel("ink", srgb("#281810"), 0.4)}

# ---------------- the strip ----------------
W, H, T = 0.18, 0.05, 0.010          # 18 x 5 cm, 1 cm thick
root = bpy.data.objects.new("strip", None); col.objects.link(root)
root.rotation_euler = (math.radians(-6), 0, 0)   # leaning back a little on its bottom edge
FOOT = 0.0


def box(name, x0, x1, y0, y1, z0, z1, mat, parent=root, bevel=0.0, seg=1):
    bm = bmesh.new(); bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts: v.co = Vector(((x0 + x1) / 2 + v.co.x * (x1 - x0), (y0 + y1) / 2 + v.co.y * (y1 - y0), (z0 + z1) / 2 + v.co.z * (z1 - z0)))
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free()
    if mat: me.materials.append(mat)
    o = bpy.data.objects.new(name, me); col.objects.link(o); o.parent = parent
    if bevel:
        bv = o.modifiers.new("bevel", "BEVEL"); bv.width = bevel; bv.segments = seg; bv.limit_method = "ANGLE"; bv.harden_normals = True
    return o


def cutter(name, x0, x1, y0, y1, z0, z1):
    o = box(name, x0, x1, y0, y1, z0, z1, None); o.display_type = "WIRE"; o.hide_render = True
    return o


# the layout (x across, z up from the desk): the trough and label at the left, her niche, two buttons, the CPU TIME readout
TR = (-0.084, -0.024, 0.031, 0.040)     # progress trough x0, x1, z0, z1
LB = (-0.084, -0.024, 0.009, 0.026)     # label field
NS, NX, NZ = 0.036, 0.000, 0.025        # niche: side, centre
BT = [(0.027, 0.034), (0.042, 0.034)]   # buttons: centres (x, z), 0.011 square
RD = (0.052, 0.084, 0.009, 0.026)       # readout field
panel = box("panel", -W / 2, W / 2, 0, T, 0.0, H, M["powder"])
cuts = [cutter("c-trough", TR[0], TR[1], -0.001, 0.0022, TR[2], TR[3]),
        cutter("c-label", LB[0], LB[1], -0.001, 0.0016, LB[2], LB[3]),
        cutter("c-readout", RD[0], RD[1], -0.001, 0.0016, RD[2], RD[3]),
        cutter("c-niche", NX - NS / 2, NX + NS / 2, -0.001, T + 0.001, NZ - NS / 2, NZ + NS / 2)]
for c in cuts:
    bo = panel.modifiers.new(c.name, "BOOLEAN"); bo.operation = "DIFFERENCE"; bo.object = c; bo.solver = "EXACT"
bv = panel.modifiers.new("bevel", "BEVEL"); bv.width = 0.0011; bv.segments = 1; bv.limit_method = "ANGLE"; bv.harden_normals = True   # Motif: flat chamfers
panel.data.polygons.foreach_set("use_smooth", [True] * len(panel.data.polygons))

# her niche: deeper inside than the strip is thick (it's a way into another space). Its walls face inward and are seen only
# from inside: from outside (over the top, from the side) they're invisible, so the strip still looks 1 cm thick.
def niche_mat():
    m = powder_coat("niche", (0.42, 0.42, 0.4, 1)); nt = m.node_tree; b = nt.nodes["Principled BSDF"]
    out = nt.nodes["Material Output"]; mix = nt.nodes.new("ShaderNodeMixShader"); tr = nt.nodes.new("ShaderNodeBsdfTransparent")
    geo = nt.nodes.new("ShaderNodeNewGeometry")
    nt.links.new(geo.outputs["Backfacing"], mix.inputs[0]); nt.links.new(b.outputs[0], mix.inputs[1]); nt.links.new(tr.outputs[0], mix.inputs[2])
    nt.links.new(mix.outputs[0], out.inputs["Surface"]); return m
ND = 0.042
x0, x1, z0, z1, y0 = NX - NS / 2, NX + NS / 2, NZ - NS / 2, NZ + NS / 2, T - 0.0005
bm = bmesh.new()
for quad in (((x0, ND, z0), (x1, ND, z0), (x1, ND, z1), (x0, ND, z1)),   # back, facing -y (toward the mouth)
             ((x0, y0, z0), (x0, ND, z0), (x0, ND, z1), (x0, y0, z1)),   # left wall, facing +x
             ((x1, y0, z1), (x1, ND, z1), (x1, ND, z0), (x1, y0, z0)),   # right wall, facing -x
             ((x0, y0, z1), (x0, ND, z1), (x1, ND, z1), (x1, y0, z1)),   # ceiling, facing -z
             ((x1, y0, z0), (x1, ND, z0), (x0, ND, z0), (x0, y0, z0))):  # floor, facing +z
    bm.faces.new([bm.verts.new(Vector(v)) for v in quad])
me = bpy.data.meshes.new("niche"); bm.to_mesh(me); bm.free(); me.materials.append(niche_mat())
nicheo = bpy.data.objects.new("niche", me); col.objects.link(nicheo); nicheo.parent = root

# the progress bar: anodised green in the trough's floor
def bar(frac):
    if frac <= 0: return None
    x0 = TR[0] + 0.0012; x1 = x0 + (TR[1] - TR[0] - 0.0024) * frac
    return box("bar", x0, x1, 0.0011, 0.0022, TR[2] + 0.0012, TR[3] - 0.0012, M["green"], bevel=0.0003, seg=2)

# the label: a light enamel field with raised dark pixel letters
box("label-field", LB[0] + 0.0004, LB[1] - 0.0004, 0.0012, 0.0016, LB[2] + 0.0004, LB[3] - 0.0004, M["field"])
box("readout-field", RD[0] + 0.0004, RD[1] - 0.0004, 0.0012, 0.0016, RD[2] + 0.0004, RD[3] - 0.0004, M["field"])
PX = 0.0011


def pixels(rows, cx, cz, name):
    cells = [(i, j) for j, r in enumerate(rows) for i, c in enumerate(r) if c == "#"]
    wcols = max(i for i, _ in cells) + 1
    bm = bmesh.new()
    for i, j in cells:
        x = cx + (i - wcols / 2 + 0.5) * PX; z = cz + (len(rows) / 2 - 0.5 - j) * PX
        r = bmesh.ops.create_cube(bm, size=1.0)
        for v in r["verts"]: v.co = Vector((x + v.co.x * PX * 0.92, 0.0009 + v.co.y * 0.0006, z + v.co.z * PX * 0.92))
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free(); me.materials.append(M["ink"])
    o = bpy.data.objects.new(name, me); col.objects.link(o); o.parent = root
    bv = o.modifiers.new("bevel", "BEVEL"); bv.width = 0.00012; bv.segments = 2
    return o

def text(body, x, z, size, name, mat):
    cu = bpy.data.curves.new(name, "FONT"); cu.body = body; cu.size = size; cu.extrude = 0.00012; cu.align_x = "CENTER"; cu.align_y = "CENTER"
    cu.materials.append(mat)
    o = bpy.data.objects.new(name, cu); col.objects.link(o); o.parent = root
    o.location = (x, 0.0013, z); o.rotation_euler = (math.radians(90), 0, 0)
    return o

# the buttons: raised square keys with the same chamfers
for k, (bx, bz) in enumerate(BT):
    box(f"button{k}", bx - 0.0055, bx + 0.0055, -0.0022, 0.0002, bz - 0.0055, bz + 0.0055, M["powder"], bevel=0.0008)
text("CPU TIME", (RD[0] + RD[1]) / 2, 0.033, 0.0045, "cpu-caption", M["dark"]).location.y = -0.00005
readout = text("0:00:00", (RD[0] + RD[1]) / 2, (RD[2] + RD[3]) / 2, 0.0072, "readout", M["ink"])

# ---------------- her ----------------
R = 0.0158
bpy.ops.mesh.primitive_uv_sphere_add(radius=R, segments=96, ring_count=48); her = bpy.context.object; her.name = "idle"
her.parent = root; her.location = (NX, R * 0.72, NZ - NS / 2 + R + 0.0003)   # sitting on the niche floor, her front just out of the mouth
bpy.ops.object.shade_smooth(); her.data.materials.append(clay("clay", "#FFD633"))

# her face: pieces of clay pressed onto the ball (the shapes of the model sheet, on its 32-cell grid: U = one cell). Each piece
# is a fine grid over its shape that follows the sphere, rises in a rounded profile and sinks at its edge into the yellow.
U = R / 15


def piece(name, sdf, box, height, mat, soft=0.7, res=0.12, sink=0.3, lift=0.0):
    x0, x1, y0, y1 = box; n = int((x1 - x0) / (res * U)) + 2; mrow = int((y1 - y0) / (res * U)) + 2
    bm = bmesh.new(); V = {}
    for i in range(n):
        for j in range(mrow):
            x = x0 + (x1 - x0) * i / (n - 1); y = y0 + (y1 - y0) * j / (mrow - 1); d = sdf(x, y)
            if d > 0.25 * U: continue
            t = min(1.0, max(0.0, -d / (soft * U))); h = height * U * t * t * (3 - 2 * t) - sink * U + lift * U
            r = math.sqrt(max(0.0, R * R - x * x - y * y))
            V[i, j] = bm.verts.new(Vector((x, -(r + h), y)))
    for i in range(n - 1):
        for j in range(mrow - 1):
            q = [V.get(k) for k in ((i, j), (i, j + 1), (i + 1, j + 1), (i + 1, j))]
            if all(q): bm.faces.new(q)
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free(); me.materials.append(mat)
    me.polygons.foreach_set("use_smooth", [True] * len(me.polygons))
    o = bpy.data.objects.new(name, me); col.objects.link(o); o.parent = her
    return o


def ellipse(cx, cy, a, b):
    return lambda x, y: (math.hypot((x - cx) / a, (y - cy) / b) - 1) * min(a, b)


INK, TONGUE = clay("dark clay", "#281810", 0.42, 0.05), clay("tongue clay", "#E95450", 0.45, 0.2)
CATCH, BLUSH = clay("white clay", "#FFFFFF", 0.4, 0.1), clay("blush", "#F68C58", 0.55, 0.15)
for sx in (-1, 1):
    ex, ey = sx * 4.5 * U, 5.5 * U
    piece(f"eye{sx}", ellipse(ex, ey, 1.6 * U, 3.0 * U), (ex - 2 * U, ex + 2 * U, ey - 3.5 * U, ey + 3.5 * U), 0.7, INK)
    cx, cy = ex - 0.75 * U, ey + 1.6 * U
    piece(f"catch{sx}", ellipse(cx, cy, 0.55 * U, 0.55 * U), (cx - U, cx + U, cy - U, cy + U), 0.45, CATCH, soft=0.4, res=0.06, lift=0.55)
    bx, by = sx * 10.5 * U, 0.3 * U
    piece(f"blush{sx}", ellipse(bx, by, 1.7 * U, 0.55 * U), (bx - 2.2 * U, bx + 2.2 * U, by - U, by + U), 0.35, BLUSH, soft=0.5, sink=0.2)
MW, MD, MY = 9 * U, 7 * U, -1.5 * U   # the open D: flat top, round bottom
piece("mouth", lambda x, y: max(y - MY, (math.hypot(x / MW, (y - MY) / MD) - 1) * MD), (-MW - U, MW + U, MY - MD - U, MY + U), 0.6, INK)
piece("tongue", ellipse(0, MY - 0.6 * MD, 0.3 * MW, 0.24 * MD), (-0.36 * MW, 0.36 * MW, MY - 0.9 * MD, MY - 0.3 * MD), 0.3, TONGUE,
      soft=0.6, sink=0.0, lift=0.2)   # lying in the mouth: its edge stays under the dark clay's top
tex = bpy.data.textures.new("lumps", "CLOUDS"); tex.noise_scale = 0.008; tex.noise_depth = 3
dm = her.modifiers.new("lumps", "DISPLACE"); dm.texture = tex; dm.strength = 0.00035; dm.mid_level = 0.5; dm.texture_coords = "OBJECT"

# the desk: a shadow catcher
bpy.ops.mesh.primitive_plane_add(size=2); floor = bpy.context.object; floor.is_shadow_catcher = True

# ---------------- studio ----------------
w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True; wn = w.node_tree
env = wn.nodes.new("ShaderNodeTexEnvironment")
env.image = bpy.data.images.load(os.path.join(os.path.dirname(bpy.app.binary_path), f"{bpy.app.version[0]}.{bpy.app.version[1]}",
                                              "datafiles", "studiolights", "world", "studio.exr"))
wmap = wn.nodes.new("ShaderNodeMapping"); wmap.inputs["Rotation"].default_value = (0, 0, math.radians(180))
wn.links.new(wn.nodes.new("ShaderNodeTexCoord").outputs["Generated"], wmap.inputs["Vector"]); wn.links.new(wmap.outputs["Vector"], env.inputs["Vector"])
wn.links.new(env.outputs["Color"], wn.nodes["Background"].inputs["Color"]); wn.nodes["Background"].inputs["Strength"].default_value = 0.25
tgt = Vector((0, 0, 0.025))
for name, off, size, energy, colr, shadow in (("key", (-0.25, -0.3, 0.35), 0.15, 14.0, (1.0, 0.95, 0.88), True),
                                               ("rim", (0.3, 0.25, 0.2), 0.12, 3.0, (0.9, 0.95, 1.0), False),
                                               ("fill", (0.35, -0.3, 0.1), 0.3, 2.5, (0.95, 0.97, 1.0), False)):
    Ld = bpy.data.lights.new(name, "AREA"); Ld.size = size; Ld.energy = energy; Ld.color = colr; Ld.use_shadow = shadow
    o = bpy.data.objects.new(name, Ld); col.objects.link(o); o.location = tgt + Vector(off); o.visible_camera = False
    o.rotation_euler = (tgt - o.location).to_track_quat("-Z", "Y").to_euler()

cam_d = bpy.data.cameras.new("cam"); camo = bpy.data.objects.new("cam", cam_d); col.objects.link(camo); sc.camera = camo
cam_d.clip_start = 0.005; cam_d.clip_end = 10


def look(pos, at, lens, rx, ry):
    camo.location = Vector(pos); camo.rotation_euler = (Vector(at) - camo.location).to_track_quat("-Z", "Y").to_euler()
    cam_d.lens = lens; sc.render.resolution_x, sc.render.resolution_y = rx, ry


def state(name):
    for o in [o for o in col.objects if o.name.startswith(("bar", "letters"))]: bpy.data.objects.remove(o)
    busy = name == "busy"
    bar(0.62 if busy else 0.0)
    pixels(BUSY_TXT if busy else IDLE_TXT, (LB[0] + LB[1]) / 2, (LB[2] + LB[3]) / 2, "letters")
    readout.data.body = "0:01:37" if busy else "0:00:00"


VIEWS = {   # name: state, camera position, target, lens (mm), resolution
    "idle":   ("idle", (-0.15, -0.42, 0.17), (0.0, 0.0, 0.024), 70, 1400, 700),
    "busy":   ("busy", (-0.15, -0.42, 0.17), (0.0, 0.0, 0.024), 70, 1400, 700),
    "her":    ("idle", (-0.05, -0.16, 0.06), (0.0, 0.0, 0.026), 100, 900, 900),
    "bevels": ("busy", (-0.16, -0.12, 0.07), (-0.05, 0.0, 0.024), 100, 1100, 800),
}
for name, (st, pos, at, lens, rx, ry) in VIEWS.items():
    if ONLY and name not in ONLY: continue
    state(st); look(pos, at, lens, rx, ry)
    sc.render.filepath = os.path.join(OUT, f"{name}.png")
    bpy.ops.render.render(write_still=True)
    print("rendered", name, flush=True)
