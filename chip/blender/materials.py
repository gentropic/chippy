# Chip's real materials, shared by look_test.py and render_frames.py. The page's preview materials carry names
# (steel, chrome, lid, grip, white, black, rock); remap() swaps them for these on every imported object.
import os

import bpy


def srgb(h):
    c = [int(h[i:i + 2], 16) / 255 for i in (1, 3, 5)]
    return tuple(v / 12.92 if v <= 0.04045 else ((v + 0.055) / 1.055) ** 2.4 for v in c)


def _new(name):
    m = bpy.data.materials.new(name); m.use_nodes = True
    return m, m.node_tree, m.node_tree.nodes["Principled BSDF"]


def _obj(nt):
    return nt.nodes.new("ShaderNodeTexCoord").outputs["Object"]


def steel(kind="between"):
    """Forged tool steel. polished / satin / between (the chosen look: mostly polished, a light satin sheen)."""
    m, nt, p = _new("steel-" + kind)
    p.inputs["Metallic"].default_value = 1.0
    p.inputs["Base Color"].default_value = (0.72, 0.73, 0.75, 1)
    nz = nt.nodes.new("ShaderNodeTexNoise"); nz.inputs["Scale"].default_value = 0.35; nt.links.new(_obj(nt), nz.inputs["Vector"])
    mr = nt.nodes.new("ShaderNodeMapRange"); nt.links.new(nz.outputs["Fac"], mr.inputs["Value"])
    lo, hi = {"polished": (0.07, 0.17), "satin": (0.22, 0.36), "between": (0.13, 0.24)}[kind]
    mr.inputs["To Min"].default_value, mr.inputs["To Max"].default_value = lo, hi
    nt.links.new(mr.outputs["Result"], p.inputs["Roughness"])
    if kind != "polished":   # brushing: fine streaks along the head's length (object x), a little anisotropy
        mp = nt.nodes.new("ShaderNodeMapping"); mp.inputs["Scale"].default_value = (0.6, 40, 40); nt.links.new(_obj(nt), mp.inputs["Vector"])
        st = nt.nodes.new("ShaderNodeTexNoise"); st.inputs["Scale"].default_value = 3.0; st.inputs["Detail"].default_value = 6
        nt.links.new(mp.outputs["Vector"], st.inputs["Vector"])
        bm = nt.nodes.new("ShaderNodeBump"); bm.inputs["Strength"].default_value = 0.08 if kind == "satin" else 0.035
        nt.links.new(st.outputs["Fac"], bm.inputs["Height"]); nt.links.new(bm.outputs["Normal"], p.inputs["Normal"])
        p.inputs["Anisotropic"].default_value = 0.5 if kind == "satin" else 0.25
    return m


def vinyl():
    """The blue grip: plain satin vinyl (the dimples didn't earn their keep)."""
    m, nt, p = _new("grip")
    p.inputs["Base Color"].default_value = (*srgb("#2a3f94"), 1)
    p.inputs["Roughness"].default_value = 0.48
    p.inputs["Coat Weight"].default_value = 0.25; p.inputs["Coat Roughness"].default_value = 0.35
    return m


def enamel(name, color, rough):
    m, nt, p = _new(name)
    p.inputs["Base Color"].default_value = (*color, 1); p.inputs["Roughness"].default_value = rough
    p.inputs["Coat Weight"].default_value = 0.4; p.inputs["Coat Roughness"].default_value = 0.08
    return m


def stone():
    """The outcrop: the page's dipping strata (vertex colours) as gritty sandstone: grain, pits, mottling."""
    m, nt, p = _new("rock")
    ca = nt.nodes.new("ShaderNodeVertexColor")
    mott = nt.nodes.new("ShaderNodeTexNoise"); mott.inputs["Scale"].default_value = 0.25; mott.inputs["Detail"].default_value = 4
    nt.links.new(_obj(nt), mott.inputs["Vector"])
    mul = nt.nodes.new("ShaderNodeMix"); mul.data_type = "RGBA"; mul.blend_type = "MULTIPLY"; mul.inputs["Factor"].default_value = 0.35
    nt.links.new(ca.outputs["Color"], mul.inputs["A"]); nt.links.new(mott.outputs["Color"], mul.inputs["B"]); nt.links.new(mul.outputs["Result"], p.inputs["Base Color"])
    p.inputs["Roughness"].default_value = 0.95
    grit = nt.nodes.new("ShaderNodeTexNoise"); grit.inputs["Scale"].default_value = 3.5; grit.inputs["Detail"].default_value = 12; grit.inputs["Roughness"].default_value = 0.7
    nt.links.new(_obj(nt), grit.inputs["Vector"])
    pits = nt.nodes.new("ShaderNodeTexVoronoi"); pits.inputs["Scale"].default_value = 0.6; nt.links.new(_obj(nt), pits.inputs["Vector"])
    add = nt.nodes.new("ShaderNodeMath"); add.operation = "ADD"; nt.links.new(grit.outputs["Fac"], add.inputs[0]); nt.links.new(pits.outputs["Distance"], add.inputs[1])
    bm = nt.nodes.new("ShaderNodeBump"); bm.inputs["Strength"].default_value = 1.0; bm.inputs["Distance"].default_value = 0.5
    nt.links.new(add.outputs["Value"], bm.inputs["Height"]); nt.links.new(bm.outputs["Normal"], p.inputs["Normal"])
    return m


def library(steel_kind="between"):
    lib = {"steel": steel(steel_kind), "chrome": steel("polished"), "lid": steel("satin"), "grip": vinyl(),
           "white": enamel("eye", srgb("#f4f2ec"), 0.25), "black": enamel("pupil", srgb("#0c0c10"), 0.2), "rock": stone()}
    for m in lib.values(): m.use_fake_user = True   # survive orphans_purge between frames
    return lib


def remap(objects, lib):
    """Swap the preview materials for the real ones, by name; smooth-shade everything."""
    ours = set(lib.values())
    for o in objects:
        if o.type != "MESH": continue
        for slot in o.material_slots:
            if slot.material in ours or not slot.material: continue
            base = slot.material.name.split(".")[0]
            if base in lib: slot.material = lib[base]
        for poly in o.data.polygons: poly.use_smooth = True


def studio(sc, target, hdri_strength=0.9):
    """Blender's bundled studio HDRI (reflections make the steel) + a soft key and a rim."""
    from mathutils import Vector
    w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True; nt = w.node_tree
    env = nt.nodes.new("ShaderNodeTexEnvironment")
    env.image = bpy.data.images.load(os.path.join(os.path.dirname(bpy.app.binary_path), f"{bpy.app.version[0]}.{bpy.app.version[1]}",
                                                  "datafiles", "studiolights", "world", "studio.exr"))
    nt.links.new(env.outputs["Color"], nt.nodes["Background"].inputs["Color"]); nt.nodes["Background"].inputs["Strength"].default_value = hdri_strength
    for name, off, size, energy, col in (("key", (-4, -5, 5), 4, 700, (1.0, 0.96, 0.9)), ("rim", (3, 5, 3), 3, 600, (0.9, 0.95, 1.0))):
        L = bpy.data.lights.new(name, "AREA"); L.size = size; L.energy = energy; L.color = col
        o = bpy.data.objects.new(name, L); o.location = target + Vector(off); sc.collection.objects.link(o)
        o.rotation_euler = (target - o.location).to_track_quat("-Z", "Y").to_euler()
