# The analyser scope's housing, rendered in Cycles for scope.c: moulded yellow plastic with a textured finish, a rubber
# eyecup, a recessed display with a glass cover, rubber keys with printed legends in their wells, and an LED on HOLD.
# The lens and the screen are holdouts (transparent): the scope draws the live view and readouts there.
#   blender -b -P render_housing.py -- layout.json <outdir> [samples] [--only up,down,led,glass]
# layout.json comes from `scope.exe --layout` (pixels at 4 px/unit). Outputs housing_up.png, housing_down.png (every key
# pressed), housing_led.png (HOLD's LED lit) and glass.png (only the reflections on the lens and display glass).
import bpy, bmesh, json, math, os, sys
from mathutils import Vector

argv = sys.argv[sys.argv.index("--") + 1:]
L = json.load(open(argv[0])); OUT = os.path.abspath(argv[1])
SAMPLES = int(argv[2]) if len(argv) > 2 and argv[2].isdigit() else 96
ONLY = argv[argv.index("--only") + 1].split(",") if "--only" in argv else ["up", "down", "led", "glass"]
os.makedirs(OUT, exist_ok=True)
W, H, CX, CY, RL, RC, CORNER = L["W"], L["H"], L["cx"], L["cy"], L["rl"], L["rc"], L["corner"]
S = 0.000125                     # metres per pixel (0.5 mm per unit): the instrument is ~10 x 14 cm
PRESS = 7                        # how far a key travels (px)


def P(x, y, d=0.0):              # layout pixels (x right, y down) + depth d (px, + = into the body) -> Blender
    return Vector(((x - W / 2) * S, d * S, (H / 2 - y) * S))


# ---------------- scene ----------------
bpy.ops.wm.read_factory_settings(use_empty=True)
sc = bpy.context.scene
sc.render.engine = "CYCLES"; sc.cycles.device = "CPU"; sc.cycles.samples = SAMPLES; sc.cycles.use_denoising = True
sc.render.film_transparent = True; sc.cycles.film_transparent_glass = True
sc.render.resolution_x, sc.render.resolution_y = W, H; sc.render.resolution_percentage = 100
sc.view_settings.view_transform = "Standard"; sc.view_settings.look = "None"; sc.view_settings.exposure = -0.7
col = bpy.context.collection


def node(nt, kind, **kw):
    n = nt.nodes.new(kind)
    for k, v in kw.items():
        if k in n.inputs: n.inputs[k].default_value = v
        else: setattr(n, k, v)
    return n


def mat(name, base, rough, **kw):
    m = bpy.data.materials.new(name); m.use_nodes = True; nt = m.node_tree; b = nt.nodes["Principled BSDF"]
    b.inputs["Base Color"].default_value = (*base, 1); b.inputs["Roughness"].default_value = rough
    for k, v in kw.items():
        if k in ("grain", "grain_scale", "stipple", "wear"): continue
        b.inputs[k].default_value = v
    if kw.get("stipple"):   # a field instrument's moulded grain (Mold-Tech / VDI 3400 style): pebbles of ~0.4 mm over a finer sand
        tc = nt.nodes.new("ShaderNodeTexCoord").outputs["Object"]
        vo = node(nt, "ShaderNodeTexVoronoi", **{"Scale": 700.0, "Randomness": 1.0}); vo.feature = "F1"; nt.links.new(tc, vo.inputs["Vector"])
        sand = node(nt, "ShaderNodeTexNoise", **{"Scale": 5000.0, "Detail": 2.0}); nt.links.new(tc, sand.inputs["Vector"])
        inv = node(nt, "ShaderNodeMath", operation="SUBTRACT"); inv.inputs[0].default_value = 1.0; nt.links.new(vo.outputs["Distance"], inv.inputs[1])
        mix = node(nt, "ShaderNodeMath", operation="MULTIPLY_ADD"); mix.inputs[1].default_value = 0.25; nt.links.new(sand.outputs["Fac"], mix.inputs[0]); nt.links.new(inv.outputs[0], mix.inputs[2])
        bp = node(nt, "ShaderNodeBump", **{"Strength": kw["stipple"], "Distance": 0.00016}); nt.links.new(mix.outputs[0], bp.inputs["Height"])
        nt.links.new(bp.outputs["Normal"], b.inputs["Normal"])
    if kw.get("wear"):   # field use: scratches, grime in the crevices, a worn rim
        tc = nt.nodes.new("ShaderNodeTexCoord").outputs["Object"]
        scratch = None
        for ang, sc_ in ((0.35, 900.0), (-0.9, 1100.0), (1.6, 750.0)):   # fine scratches in three directions
            rot = node(nt, "ShaderNodeMapping"); rot.inputs["Rotation"].default_value = (0, ang, 0); nt.links.new(tc, rot.inputs["Vector"])   # turn, then stretch
            mp = node(nt, "ShaderNodeMapping"); mp.inputs["Scale"].default_value = (sc_, 40.0, sc_ * 0.02); nt.links.new(rot.outputs["Vector"], mp.inputs["Vector"])
            nz = node(nt, "ShaderNodeTexNoise", **{"Scale": 1.0, "Detail": 1.0}); nt.links.new(mp.outputs["Vector"], nz.inputs["Vector"])
            th = node(nt, "ShaderNodeMapRange", **{"From Min": 0.66, "From Max": 0.70}); nt.links.new(nz.outputs["Fac"], th.inputs["Value"])
            patch = node(nt, "ShaderNodeTexNoise", **{"Scale": 60.0 + sc_ * 0.02, "Detail": 2.0}); nt.links.new(tc, patch.inputs["Vector"])   # scratches come in patches
            pm = node(nt, "ShaderNodeMapRange", **{"From Min": 0.55, "From Max": 0.65}); nt.links.new(patch.outputs["Fac"], pm.inputs["Value"])
            one = node(nt, "ShaderNodeMath", operation="MULTIPLY"); nt.links.new(th.outputs["Result"], one.inputs[0]); nt.links.new(pm.outputs["Result"], one.inputs[1])
            if scratch is None: scratch = one.outputs[0]
            else:
                mx = node(nt, "ShaderNodeMath", operation="MAXIMUM"); nt.links.new(scratch, mx.inputs[0]); nt.links.new(one.outputs[0], mx.inputs[1]); scratch = mx.outputs[0]
        rough = node(nt, "ShaderNodeMath", operation="MULTIPLY_ADD"); rough.inputs[1].default_value = -0.3; rough.inputs[2].default_value = b.inputs["Roughness"].default_value
        nt.links.new(scratch, rough.inputs[0]); nt.links.new(rough.outputs[0], b.inputs["Roughness"])
        ao = nt.nodes.new("ShaderNodeAmbientOcclusion"); ao.inputs["Distance"].default_value = 0.004   # grime where it can't be wiped
        geo = nt.nodes.new("ShaderNodeNewGeometry")
        rim = node(nt, "ShaderNodeMapRange", **{"From Min": 0.52, "From Max": 0.62}); nt.links.new(geo.outputs["Pointiness"], rim.inputs["Value"])
        base = b.inputs["Base Color"].default_value[:]
        c1 = node(nt, "ShaderNodeMix"); c1.data_type = "RGBA"; S_ = {x.identifier: x for x in c1.inputs}   # base -> grime
        S_["A_Color"].default_value = (base[0] * 0.45, base[1] * 0.36, base[2] * 0.3 + 0.01, 1); S_["B_Color"].default_value = base
        nt.links.new(ao.outputs["AO"], S_["Factor_Float"])
        c2 = node(nt, "ShaderNodeMix"); c2.data_type = "RGBA"; S2 = {x.identifier: x for x in c2.inputs}   # + worn rim and scratches: paler
        nt.links.new([o for o in c1.outputs if o.identifier == "Result_Color"][0], S2["A_Color"]); S2["B_Color"].default_value = (1.0, 0.78, 0.35, 1)
        wear = node(nt, "ShaderNodeMath", operation="MAXIMUM"); nt.links.new(scratch, wear.inputs[0])
        rw = node(nt, "ShaderNodeMath", operation="MULTIPLY"); rw.inputs[1].default_value = 0.35; nt.links.new(rim.outputs["Result"], rw.inputs[0]); nt.links.new(rw.outputs[0], wear.inputs[1])
        ws = node(nt, "ShaderNodeMath", operation="MULTIPLY"); ws.inputs[1].default_value = 0.45; nt.links.new(wear.outputs[0], ws.inputs[0])
        nt.links.new(ws.outputs[0], S2["Factor_Float"])
        nt.links.new([o for o in c2.outputs if o.identifier == "Result_Color"][0], b.inputs["Base Color"])
    if kw.get("grain"):   # a fine texture (rubber)
        tc = nt.nodes.new("ShaderNodeTexCoord").outputs["Object"]
        n1 = node(nt, "ShaderNodeTexNoise", **{"Scale": kw.get("grain_scale", 5200.0), "Detail": 3.0, "Roughness": 0.6}); nt.links.new(tc, n1.inputs["Vector"])
        bp = node(nt, "ShaderNodeBump", **{"Strength": kw["grain"], "Distance": 0.00002}); nt.links.new(n1.outputs["Fac"], bp.inputs["Height"])
        nt.links.new(bp.outputs["Normal"], b.inputs["Normal"])
    return m


M = {
    "yellow": mat("yellow ABS", (1.0, 0.52, 0.0), 0.66, **{"Specular IOR Level": 0.25, "Subsurface Weight": 0.03, "stipple": 1.0, "wear": 1}),
    "rubber": mat("rubber", (0.022, 0.022, 0.024), 0.72, **{"Sheen Weight": 0.35, "Sheen Roughness": 0.5, "grain": 0.3, "grain_scale": 3800.0}),
    "bezel": mat("display bezel", (0.012, 0.012, 0.013), 0.45),
    "ink": mat("legend ink", (0.80, 0.80, 0.76), 0.55),
    "led_off": mat("LED off", (0.25, 0.02, 0.01), 0.12, **{"Transmission Weight": 0.4}),
    "led_on": mat("LED on", (1.0, 0.15, 0.03), 0.12, **{"Emission Color": (1.0, 0.18, 0.04, 1), "Emission Strength": 40.0}),
    "glass": mat("cover glass", (1, 1, 1), 0.03, **{"Transmission Weight": 1.0, "IOR": 1.5}),
}
hold = bpy.data.materials.new("holdout"); hold.use_nodes = True
hold.node_tree.nodes.remove(hold.node_tree.nodes["Principled BSDF"])
hold.node_tree.links.new(hold.node_tree.nodes.new("ShaderNodeHoldout").outputs[0], hold.node_tree.nodes["Material Output"].inputs["Surface"])
M["holdout"] = hold


# ---------------- geometry helpers ----------------
def prism(name, outline, d0, d1, material, bevel=0.0, seg=4, smooth=True):
    """Extrude a closed 2D outline (layout pixels, clockwise on screen) from depth d0 to d1."""
    bm = bmesh.new()
    front = [bm.verts.new(P(x, y, d0)) for x, y in outline]; back = [bm.verts.new(P(x, y, d1)) for x, y in outline]
    n = len(outline)
    bm.faces.new(front); bm.faces.new(list(reversed(back)))
    for i in range(n):
        bm.faces.new([front[i], back[i], back[(i + 1) % n], front[(i + 1) % n]])
    bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
    me = bpy.data.meshes.new(name); bm.to_mesh(me); bm.free()
    if material: me.materials.append(material)
    o = bpy.data.objects.new(name, me); col.objects.link(o)
    if bevel:
        bv = o.modifiers.new("bevel", "BEVEL"); bv.width = bevel * S; bv.segments = seg; bv.limit_method = "ANGLE"; bv.angle_limit = math.radians(40)
        bv.harden_normals = False
    if smooth:
        me.polygons.foreach_set("use_smooth", [True] * len(me.polygons))
        o.modifiers.new("wn", "WEIGHTED_NORMAL").keep_sharp = True
    return o


def rrect(x0, y0, x1, y1, r, n=10):
    pts = []
    for cxr, cyr, a0 in ((x1 - r, y0 + r, 90), (x1 - r, y1 - r, 0), (x0 + r, y1 - r, -90), (x0 + r, y0 + r, 180)):
        for k in range(n + 1):
            a = math.radians(a0 - 90 * k / n); pts.append((cxr + r * math.cos(a), cyr - r * math.sin(a)))
    return pts


def circle(cx, cy, r, n=128):
    return [(cx + r * math.cos(-2 * math.pi * k / n), cy - r * math.sin(-2 * math.pi * k / n)) for k in range(n)]


def cutter(name, outline, d0, d1):
    o = prism(name, outline, d0, d1, None, smooth=False); o.display_type = "WIRE"; o.hide_render = True
    return o


# the body: a tombstone (the lens housing's circle over a rounded block), 7.5 mm deep, a generous moulded round-over
R = W / 2
outline = [(CX + R * math.cos(math.pi - math.pi * k / 96), CY - R * math.sin(math.pi - math.pi * k / 96)) for k in range(97)]
for cxr, cyr, a0 in ((W - CORNER, H - CORNER, 0), (CORNER, H - CORNER, -90)):
    for k in range(13):
        a = math.radians(a0 - 90 * k / 12); outline.append((cxr + CORNER * math.cos(a), cyr - CORNER * math.sin(a)))
body = prism("body", outline, 0, 150, M["yellow"], smooth=True)
BIG = 42   # the round-over of the shell's silhouette (px): its volume
cuts = [cutter("c-lens", circle(CX, CY, RC - 4), -5, 160)]
sl, st, sr, sb = L["screen"]
cuts.append(cutter("c-display", rrect(sl - 9, st - 9, sr + 9, sb + 9, 22), -5, 9))
for k in L["keys"]:
    x0, y0, x1, y1 = k["rect"]; cuts.append(cutter("c-well", rrect(x0 - 6, y0 - 6, x1 + 6, y1 + 6, 20), -5, 7))
bm = bmesh.new(); bm.from_mesh(body.data)
bw = bm.edges.layers.float.get("bevel_weight_edge") or bm.edges.layers.float.new("bevel_weight_edge")
for e in bm.edges:   # the silhouette's front rim: an edge between the front face (y ~ 0) and a side face
    ys = [v.co.y for v in e.verts]
    if all(abs(yv) < 1e-7 for yv in ys) and any(abs(f.normal.y) < 0.5 for f in e.link_faces): e[bw] = 1.0
bm.to_mesh(body.data); bm.free()
mods = list(body.modifiers)
for m in mods: body.modifiers.remove(m)
for c in cuts:
    b = body.modifiers.new(c.name, "BOOLEAN"); b.operation = "DIFFERENCE"; b.object = c; b.solver = "EXACT"
bv = body.modifiers.new("shell", "BEVEL"); bv.width = BIG * S; bv.segments = 14; bv.limit_method = "WEIGHT"; bv.profile = 0.55
bv2 = body.modifiers.new("edges", "BEVEL"); bv2.width = 3 * S; bv2.segments = 3; bv2.limit_method = "ANGLE"; bv2.angle_limit = math.radians(40)
body.modifiers.new("wn", "WEIGHTED_NORMAL").keep_sharp = True

# the rubber eyecup: a thick ring standing proud of the body, rounded lip
bm = bmesh.new()
segs = 160
def ringverts(r, d): return [bm.verts.new(P(CX + r * math.cos(2 * math.pi * k / segs), CY - r * math.sin(2 * math.pi * k / segs), d)) for k in range(segs)]
fi, fo, bi, bo = ringverts(RL, -14), ringverts(RC, -14), ringverts(RL, 40), ringverts(RC, 40)
for k in range(segs):
    j = (k + 1) % segs
    bm.faces.new([fi[k], fi[j], fo[j], fo[k]]); bm.faces.new([bo[k], bo[j], bi[j], bi[k]])
    bm.faces.new([fo[k], fo[j], bo[j], bo[k]]); bm.faces.new([bi[k], bi[j], fi[j], fi[k]])
bmesh.ops.recalc_face_normals(bm, faces=bm.faces)
me = bpy.data.meshes.new("eyecup"); bm.to_mesh(me); bm.free(); me.materials.append(M["rubber"])
cup = bpy.data.objects.new("eyecup", me); col.objects.link(cup)
me.polygons.foreach_set("use_smooth", [True] * len(me.polygons))
bv = cup.modifiers.new("lip", "BEVEL"); bv.width = 10 * S; bv.segments = 8; bv.limit_method = "ANGLE"; bv.angle_limit = math.radians(40)
cup.modifiers.new("wn", "WEIGHTED_NORMAL")

# the lens: a holdout behind it (the live view goes there), domed cover glass in front
prism("lens holdout", circle(CX, CY, RL + 3), 6, 8, M["holdout"], smooth=False)
# no cover glass on the lens: the view stays perfectly clear

# the display: a dark bezel in the pocket, the screen (holdout) and a flat cover glass
prism("bezel", rrect(sl - 8, st - 8, sr + 8, sb + 8, 20), 3, 9, M["bezel"], bevel=2, seg=3)
prism("screen holdout", rrect(sl, st, sr, sb, 14), 2.4, 3.2, M["holdout"], smooth=False)
disp_glass = prism("display glass", rrect(sl - 6, st - 6, sr + 6, sb + 6, 18), 0.6, 1.6, M["glass"], smooth=False)

# the keys: rubber caps in their wells, legends printed on top; HOLD carries an LED
keys = []
legend_size = None
for k in L["keys"]:   # first pass: the size at which every legend fits its key
    cu = bpy.data.curves.new("probe", "FONT"); cu.body = k["label"]; cu.size = 1.0
    t = bpy.data.objects.new("probe", cu); col.objects.link(t); bpy.context.view_layer.update()
    x0, y0, x1, y1 = k["rect"]; room = (x1 - x0) * (0.56 if k["label"] == "HOLD" else 0.66)
    fit = min(room / (t.dimensions.x / S), (y1 - y0) * 0.40 / (t.dimensions.y / S)) if t.dimensions.x else 99
    if k["label"] != "\u00d7": legend_size = fit if legend_size is None else min(legend_size, fit)
    bpy.data.objects.remove(t); bpy.data.curves.remove(cu)
for k in L["keys"]:
    x0, y0, x1, y1 = k["rect"]
    cap = prism("key " + k["label"], rrect(x0, y0, x1, y1, 18), -12, 7, M["rubber"], bevel=6, seg=6)
    cu = bpy.data.curves.new("legend", "FONT"); cu.body = k["label"]; cu.align_x = "CENTER"; cu.align_y = "CENTER"
    cu.materials.append(M["ink"]); cu.size = 1.0
    t = bpy.data.objects.new("legend " + k["label"], cu); col.objects.link(t)
    bpy.context.view_layer.update()
    wpx = t.dimensions.x / S if t.dimensions.x else 1; hpx = t.dimensions.y / S if t.dimensions.y else 1
    led = k["label"] == "HOLD"
    room = (x1 - x0) * (0.56 if led else 0.66)
    cu.size = legend_size * (1.25 if k["label"] == "\u00d7" else 1.0)
    ox = 9 if led else 0
    t.location = P((x0 + x1) / 2 + ox, (y0 + y1) / 2, -12.6); t.rotation_euler = (math.radians(90), 0, 0)
    parts = [cap, t]
    if led:
        bpy.ops.mesh.primitive_uv_sphere_add(radius=6 * S, segments=24, ring_count=12); l = bpy.context.object; l.name = "LED"
        bpy.ops.object.shade_smooth(); l.location = P(x0 + 20, (y0 + y1) / 2, -11); l.data.materials.append(M["led_off"])
        parts.append(l)
    keys.append(parts)

# ---------------- studio ----------------
w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True; wn = w.node_tree
env = wn.nodes.new("ShaderNodeTexEnvironment")
env.image = bpy.data.images.load(os.path.join(os.path.dirname(bpy.app.binary_path), f"{bpy.app.version[0]}.{bpy.app.version[1]}",
                                              "datafiles", "studiolights", "world", "studio.exr"))
wn.links.new(env.outputs["Color"], wn.nodes["Background"].inputs["Color"]); wn.nodes["Background"].inputs["Strength"].default_value = 0.12
C0 = P(W / 2, H / 2)
def area(name, off, size, energy, colr=(1, 1, 1), shadow=True, glossy=True, sy=None):
    Ld = bpy.data.lights.new(name, "AREA"); Ld.size = size; Ld.energy = energy; Ld.color = colr; Ld.use_shadow = shadow
    if sy: Ld.shape = "RECTANGLE"; Ld.size_y = sy
    o = bpy.data.objects.new(name, Ld); col.objects.link(o); o.location = C0 + Vector(off)
    o.rotation_euler = (C0 - o.location).to_track_quat("-Z", "Y").to_euler(); o.visible_camera = False; o.visible_glossy = glossy
    return o
area("key", (-0.17, -0.09, 0.15), 0.10, 1.5, (1.0, 0.97, 0.92))
area("fill", (0.22, -0.18, -0.05), 0.25, 0.35, (0.92, 0.95, 1.0), shadow=False)
area("top", (0.0, -0.05, 0.25), 0.3, 0.3, shadow=False)
# a softbox straight in front, up and to the left: what the glass mirrors back into the (orthographic) camera
area("window", (-0.03, -0.35, 0.05), 0.05, 3.0, shadow=False, sy=0.11).visible_diffuse = False

cam_d = bpy.data.cameras.new("cam"); cam_d.type = "ORTHO"; cam_d.ortho_scale = max(W, H) * S
cam = bpy.data.objects.new("cam", cam_d); col.objects.link(cam); sc.camera = cam
cam.location = C0 + Vector((0, -0.5, 0)); cam.rotation_euler = (math.radians(90), 0, 0); cam_d.clip_end = 2.0


def shoot(name):
    sc.render.filepath = os.path.join(OUT, name); bpy.ops.render.render(write_still=True); print("rendered", name, flush=True)


glassy = [disp_glass]
if "up" in ONLY or "down" in ONLY or "led" in ONLY:
    for g in glassy: g.hide_render = True   # the glass is its own layer
    if "up" in ONLY: shoot("housing_up.png")
    if "down" in ONLY:
        for parts in keys:
            for o in parts: o.location.y += PRESS * S
        shoot("housing_down.png")
        for parts in keys:
            for o in parts: o.location.y -= PRESS * S
    if "led" in ONLY:
        led = bpy.data.objects["LED"]; led.data.materials[0] = M["led_on"]; shoot("housing_led.png"); led.data.materials[0] = M["led_off"]
    for g in glassy: g.hide_render = False
if "glass" in ONLY:   # only the reflections on the glass, over nothing
    for o in col.objects:
        if o.type == "MESH" and o not in glassy and not o.name.startswith("c-"): o.hide_render = True
        if o.type == "FONT": o.hide_render = True
    shoot("glass.png")
