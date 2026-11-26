"""Generate crisp hard-surface low-poly cyber-mech modular .glb assets via Blender 5.2 headless.
Coordinate convention: Blender +Y = forward (-> Godot -Z), +X = right (-> Godot +X), +Z = up (-> Godot +Y).
Materials are named consistently (ArmorBase, ArmorAccent, DarkFrame, GlowCore, HazardGold) so Godot
can tint ArmorAccent/GlowCore per seat and apply Inverted-Hull dark cyber outlines at runtime.
"""
import math
import os
import sys

import bpy
import bmesh
from mathutils import Matrix, Vector

OUT_DIR = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "viewer", "assets", "models"))


def reset_scene():
    bpy.ops.wm.read_factory_settings(use_empty=True)
    # Remove any default objects
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)
    for mesh in list(bpy.data.meshes):
        bpy.data.meshes.remove(mesh, do_unlink=True)
    for mat in list(bpy.data.materials):
        bpy.data.materials.remove(mat, do_unlink=True)


def make_mat(name, rgba, metallic=0.15, roughness=0.42, emission=None, emit_strength=0.0):
    if name in bpy.data.materials:
        return bpy.data.materials[name]
    mat = bpy.data.materials.new(name=name)
    mat.use_nodes = True
    bsdf = mat.node_tree.nodes.get("Principled BSDF")
    bsdf.inputs["Base Color"].default_value = rgba
    bsdf.inputs["Metallic"].default_value = metallic
    bsdf.inputs["Roughness"].default_value = roughness
    if emission is not None and emit_strength > 0.0:
        if "Emission Color" in bsdf.inputs:
            bsdf.inputs["Emission Color"].default_value = emission
            bsdf.inputs["Emission Strength"].default_value = emit_strength
    return mat


def init_mats():
    return {
        "base": make_mat("ArmorBase", (0.78, 0.83, 0.90, 1.0), metallic=0.18, roughness=0.40),
        "accent": make_mat("ArmorAccent", (0.05, 0.78, 0.98, 1.0), metallic=0.22, roughness=0.35),
        "dark": make_mat("DarkFrame", (0.14, 0.18, 0.25, 1.0), metallic=0.45, roughness=0.48),
        "glow": make_mat("GlowCore", (0.20, 0.92, 1.0, 1.0), metallic=0.0, roughness=0.15,
                         emission=(0.20, 0.92, 1.0, 1.0), emit_strength=3.0),
        "gold": make_mat("HazardGold", (0.98, 0.68, 0.14, 1.0), metallic=0.38, roughness=0.32),
        "steel": make_mat("BrightSteel", (0.86, 0.90, 0.95, 1.0), metallic=0.72, roughness=0.24),
    }


def add_box(name, size, loc=(0, 0, 0), rot=(0, 0, 0), bevel=0.015, mat=None, taper_top=1.0, taper_y=1.0):
    bm = bmesh.new()
    bmesh.ops.create_cube(bm, size=1.0)
    for v in bm.verts:
        sx, sy, sz = size[0], size[1], size[2]
        if v.co.z > 0:
            sx *= taper_top
            sy *= taper_top
        if v.co.y > 0:
            sx *= taper_y
            sz *= taper_y
        v.co.x *= sx
        v.co.y *= sy
        v.co.z *= sz
    if bevel > 0.0:
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bevel, segments=2, affect='EDGES', clamp_overlap=True)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    obj.location = loc
    obj.rotation_euler = tuple(math.radians(a) for a in rot)
    if mat is not None:
        obj.data.materials.append(mat)
    for p in obj.data.polygons:
        p.use_smooth = False
    return obj


def add_cyl(name, r1, r2, depth, segs=12, loc=(0, 0, 0), rot=(0, 0, 0), bevel=0.008, mat=None):
    bm = bmesh.new()
    bmesh.ops.create_cone(bm, cap_ends=True, cap_tris=False, segments=segs, radius1=r1, radius2=r2, depth=depth)
    if bevel > 0.0:
        bmesh.ops.bevel(bm, geom=list(bm.edges), offset=bevel, segments=1, affect='EDGES', clamp_overlap=True)
    mesh = bpy.data.meshes.new(name)
    bm.to_mesh(mesh)
    bm.free()
    obj = bpy.data.objects.new(name, mesh)
    bpy.context.collection.objects.link(obj)
    obj.location = loc
    obj.rotation_euler = tuple(math.radians(a) for a in rot)
    if mat is not None:
        obj.data.materials.append(mat)
    for p in obj.data.polygons:
        p.use_smooth = True
    return obj


def export_glb(filename):
    os.makedirs(OUT_DIR, exist_ok=True)
    path = os.path.join(OUT_DIR, filename)
    bpy.ops.object.select_all(action='SELECT')
    bpy.ops.export_scene.gltf(
        filepath=path,
        export_format='GLB',
        use_selection=True,
        export_apply=True,
        export_yup=True,
        export_materials='EXPORT',
    )
    print(f"Exported {filename}")


# ==================== HEADS (origin at neck pivot, Z up, +Y forward) ====================

def build_head_light():
    reset_scene()
    M = init_mats()
    # Sleek tapered cyber-recon head with swept-back blade ears!
    add_box("skull", (0.44, 0.50, 0.36), loc=(0, 0.02, 0.22), bevel=0.06, mat=M["base"], taper_top=0.86, taper_y=0.78)
    add_box("hood", (0.46, 0.44, 0.16), loc=(0, -0.02, 0.35), rot=(-8, 0, 0), bevel=0.04, mat=M["accent"], taper_y=0.80)
    add_box("visor", (0.36, 0.16, 0.15), loc=(0, 0.21, 0.21), bevel=0.02, mat=M["dark"], taper_y=0.82)
    add_box("chin", (0.24, 0.22, 0.10), loc=(0, 0.16, 0.10), bevel=0.02, mat=M["accent"], taper_y=0.72)
    # Tall swept-back twin recon blade-ears (unmistakable Light silhouette!)
    for sx in (-1.0, 1.0):
        add_box(f"ear_base_{sx}", (0.09, 0.16, 0.14), loc=(sx * 0.24, -0.02, 0.26), bevel=0.015, mat=M["dark"])
        add_box(f"ear_fin_{sx}", (0.06, 0.14, 0.46), loc=(sx * 0.25, -0.14, 0.52), rot=(-32, sx * 12, 0),
                bevel=0.012, mat=M["accent"], taper_top=0.45)
        add_box(f"ear_glow_{sx}", (0.025, 0.05, 0.32), loc=(sx * 0.26, -0.11, 0.50), rot=(-32, sx * 12, 0),
                bevel=0.0, mat=M["glow"])
    export_glb("head_light.glb")


def build_head_std():
    reset_scene()
    M = init_mats()
    # Classic heroic angular AC/Gundam mecha helmet + crisp golden V-fin!
    add_box("skull", (0.48, 0.48, 0.40), loc=(0, 0.0, 0.24), bevel=0.055, mat=M["base"], taper_top=0.90)
    add_box("crown", (0.49, 0.42, 0.15), loc=(0, -0.02, 0.38), bevel=0.03, mat=M["accent"])
    add_box("crest_mid", (0.11, 0.38, 0.14), loc=(0, 0.04, 0.44), bevel=0.015, mat=M["base"])
    add_box("visor", (0.40, 0.14, 0.14), loc=(0, 0.20, 0.23), bevel=0.018, mat=M["dark"])
    add_box("faceplate", (0.30, 0.16, 0.12), loc=(0, 0.19, 0.12), bevel=0.02, mat=M["base"], taper_y=0.80)
    for sx in (-1.0, 1.0):
        # Classic bold golden V-fin
        add_box(f"vfin_{sx}", (0.34, 0.035, 0.065), loc=(sx * 0.16, 0.25, 0.43), rot=(0, sx * -26, sx * -16),
                bevel=0.006, mat=M["gold"], taper_top=0.7)
        add_cyl(f"ear_{sx}", 0.10, 0.09, 0.09, segs=8, loc=(sx * 0.27, 0.0, 0.23), rot=(0, 90, 0), mat=M["accent"])
    export_glb("head_std.glb")


def build_head_heavy():
    reset_scene()
    M = init_mats()
    # Broad armored siege bunker head + overhanging brow + dual comms whips!
    add_box("bunker", (0.58, 0.54, 0.36), loc=(0, 0.0, 0.20), bevel=0.04, mat=M["base"], taper_top=0.88)
    add_box("armor_cap", (0.62, 0.56, 0.14), loc=(0, 0.02, 0.35), bevel=0.025, mat=M["accent"])
    add_box("brow", (0.54, 0.20, 0.09), loc=(0, 0.25, 0.30), bevel=0.015, mat=M["dark"])
    add_box("visor", (0.48, 0.14, 0.13), loc=(0, 0.23, 0.20), bevel=0.015, mat=M["dark"])
    for sx in (-1.0, 1.0):
        add_box(f"cheek_{sx}", (0.14, 0.24, 0.20), loc=(sx * 0.31, 0.04, 0.20), bevel=0.018, mat=M["dark"])
        add_cyl(f"antenna_{sx}", 0.024, 0.012, 0.42, segs=8, loc=(sx * 0.32, -0.06, 0.46), rot=(-12, 0, 0), mat=M["gold"])
        add_box(f"beacon_{sx}", (0.06, 0.06, 0.06), loc=(sx * 0.32, -0.10, 0.66), bevel=0.01, mat=M["glow"])
    export_glb("head_heavy.glb")


# ==================== TORSOS (origin at waist pivot, Z up, +Y forward) ====================

def build_torso_light():
    reset_scene()
    M = init_mats()
    add_box("waist", (0.32, 0.28, 0.16), loc=(0, 0, 0.08), bevel=0.02, mat=M["dark"])
    add_box("chest", (0.44, 0.36, 0.36), loc=(0, 0.02, 0.32), bevel=0.04, mat=M["base"], taper_top=1.12, taper_y=0.85)
    add_box("front_v", (0.34, 0.18, 0.24), loc=(0, 0.18, 0.34), rot=(12, 0, 0), bevel=0.025, mat=M["accent"], taper_y=0.72)
    add_box("core", (0.12, 0.08, 0.12), loc=(0, 0.26, 0.35), bevel=0.01, mat=M["glow"])
    export_glb("torso_light.glb")


def build_torso_std():
    reset_scene()
    M = init_mats()
    add_box("waist", (0.38, 0.32, 0.16), loc=(0, 0, 0.08), bevel=0.02, mat=M["dark"])
    add_box("chest", (0.52, 0.42, 0.38), loc=(0, 0.0, 0.32), bevel=0.04, mat=M["base"], taper_top=1.08)
    add_box("breastplate", (0.44, 0.18, 0.26), loc=(0, 0.19, 0.34), rot=(8, 0, 0), bevel=0.025, mat=M["accent"])
    add_box("core", (0.14, 0.08, 0.11), loc=(0, 0.28, 0.35), bevel=0.01, mat=M["glow"])
    for sx in (-1.0, 1.0):
        add_box(f"collar_{sx}", (0.12, 0.28, 0.12), loc=(sx * 0.22, 0.0, 0.50), rot=(0, sx * -15, 0), bevel=0.015, mat=M["accent"])
    export_glb("torso_std.glb")


def build_torso_heavy():
    reset_scene()
    M = init_mats()
    # Massive hunched armored siege dreadnought hull!
    add_box("waist", (0.54, 0.48, 0.18), loc=(0, 0, 0.09), bevel=0.025, mat=M["dark"])
    add_box("hull", (0.78, 0.56, 0.44), loc=(0, 0.0, 0.34), bevel=0.045, mat=M["base"], taper_top=1.06)
    add_box("glacis", (0.64, 0.24, 0.30), loc=(0, 0.25, 0.34), rot=(15, 0, 0), bevel=0.03, mat=M["accent"])
    add_box("core", (0.24, 0.08, 0.12), loc=(0, 0.36, 0.35), bevel=0.01, mat=M["glow"])
    for sx in (-1.0, 1.0):
        # Huge twin angled reactive-armor shoulder bulkheads!
        add_box(f"bulkhead_{sx}", (0.24, 0.44, 0.34), loc=(sx * 0.46, 0.0, 0.46), rot=(0, sx * -14, 0), bevel=0.025, mat=M["accent"])
        add_box(f"vent_{sx}", (0.10, 0.08, 0.14), loc=(sx * 0.46, 0.21, 0.46), bevel=0.01, mat=M["gold"])
    export_glb("torso_heavy.glb")


# ==================== LEGS & HEAVY QUAD CHASSIS ====================

def build_leg_light():
    reset_scene()
    M = init_mats()
    # Sleek reverse-joint digitigrade chicken-walker mech leg!
    add_box("thigh", (0.13, 0.16, 0.22), loc=(0, 0.04, -0.10), rot=(-26, 0, 0), bevel=0.02, mat=M["base"])
    add_box("shin", (0.11, 0.14, 0.26), loc=(0, -0.02, -0.26), rot=(22, 0, 0), bevel=0.018, mat=M["dark"])
    add_box("foot", (0.15, 0.32, 0.09), loc=(0, 0.07, -0.37), bevel=0.018, mat=M["accent"], taper_y=0.65)
    export_glb("leg_light.glb")


def build_leg_std():
    reset_scene()
    M = init_mats()
    add_box("thigh", (0.17, 0.18, 0.20), loc=(0, 0, -0.10), bevel=0.022, mat=M["base"])
    add_box("knee", (0.16, 0.12, 0.13), loc=(0, 0.10, -0.19), rot=(12, 0, 0), bevel=0.018, mat=M["accent"])
    add_box("shin", (0.18, 0.20, 0.20), loc=(0, -0.01, -0.27), bevel=0.022, mat=M["base"])
    add_box("boot", (0.21, 0.30, 0.11), loc=(0, 0.05, -0.37), bevel=0.02, mat=M["accent"])
    export_glb("leg_std.glb")


def build_leg_heavy():
    reset_scene()
    M = init_mats()
    add_box("thigh", (0.24, 0.26, 0.22), loc=(0, 0, -0.10), bevel=0.025, mat=M["dark"])
    add_box("armor_shin", (0.28, 0.30, 0.24), loc=(0, 0.02, -0.26), bevel=0.025, mat=M["base"])
    add_box("stomper", (0.32, 0.38, 0.13), loc=(0, 0.05, -0.37), bevel=0.022, mat=M["accent"])
    export_glb("leg_heavy.glb")


def build_quad_chassis_heavy():
    reset_scene()
    M = init_mats()
    # Unmistakable 4-legged tetrapod stabilizer chassis for HEAVY_FRAME!
    add_cyl("ring", 0.38, 0.42, 0.14, segs=8, loc=(0, 0, 0.34), mat=M["dark"])
    for sx in (-1.0, 1.0):
        for sy in (-1.0, 1.0):
            ang_z = math.degrees(math.atan2(sy, sx))
            # Outrigger strut
            add_box(f"strut_{sx}_{sy}", (0.34, 0.15, 0.14), loc=(sx * 0.34, sy * 0.28, 0.30),
                    rot=(0, sx * 22, sy * sx * 35), bevel=0.018, mat=M["base"])
            # Heavy spider leg shin
            add_box(f"qleg_{sx}_{sy}", (0.16, 0.18, 0.32), loc=(sx * 0.48, sy * 0.40, 0.16),
                    rot=(sy * -16, sx * 16, 0), bevel=0.02, mat=M["accent"])
            # Ground pad + glowing hover ring
            add_box(f"qpad_{sx}_{sy}", (0.22, 0.24, 0.08), loc=(sx * 0.52, sy * 0.44, 0.04), bevel=0.015, mat=M["dark"])
            add_box(f"qglow_{sx}_{sy}", (0.14, 0.14, 0.03), loc=(sx * 0.52, sy * 0.44, 0.09), bevel=0.0, mat=M["glow"])
    export_glb("quad_chassis_heavy.glb")


# ==================== BOOSTERS (origin at back mount, +Y forward -> backpack extends toward -Y) ====================

def build_booster_std():
    reset_scene()
    M = init_mats()
    add_box("pack", (0.40, 0.22, 0.34), loc=(0, -0.10, 0.0), bevel=0.025, mat=M["dark"])
    add_box("plate", (0.32, 0.08, 0.24), loc=(0, -0.22, 0.03), bevel=0.015, mat=M["base"])
    for sx in (-1.0, 1.0):
        add_cyl(f"noz_{sx}", 0.10, 0.075, 0.22, segs=10, loc=(sx * 0.16, -0.22, -0.06), rot=(68, 0, 0), mat=M["dark"])
        add_cyl(f"ring_{sx}", 0.078, 0.078, 0.04, segs=10, loc=(sx * 0.16, -0.31, -0.10), rot=(68, 0, 0), mat=M["glow"])
    export_glb("booster_std.glb")


def build_booster_quick():
    reset_scene()
    M = init_mats()
    # WIDE SWEPT DELTA JET WINGS (1.6m span!) — instantly readable winged cyber-valkyrie silhouette!
    add_box("core", (0.34, 0.24, 0.30), loc=(0, -0.10, 0.0), bevel=0.025, mat=M["dark"])
    for sx in (-1.0, 1.0):
        # Upper primary swept delta wing
        add_box(f"wing_hi_{sx}", (0.78, 0.24, 0.055), loc=(sx * 0.48, -0.22, 0.14), rot=(0, sx * -18, sx * -26),
                bevel=0.012, mat=M["accent"], taper_top=0.85)
        add_box(f"wing_trim_{sx}", (0.68, 0.06, 0.062), loc=(sx * 0.48, -0.31, 0.14), rot=(0, sx * -18, sx * -26),
                bevel=0.0, mat=M["glow"])
        # Lower agile stabilizer blade
        add_box(f"wing_lo_{sx}", (0.50, 0.16, 0.045), loc=(sx * 0.35, -0.18, -0.08), rot=(0, sx * 16, sx * -22),
                bevel=0.01, mat=M["base"])
        add_cyl(f"noz_{sx}", 0.085, 0.06, 0.22, segs=10, loc=(sx * 0.26, -0.24, -0.02), rot=(72, 0, 0), mat=M["dark"])
    export_glb("booster_quick.glb")


def build_booster_assault():
    reset_scene()
    M = init_mats()
    # MASSIVE TWIN OVERSIZED ROCKET BOOSTERS sticking high behind shoulders!
    add_box("harness", (0.48, 0.26, 0.36), loc=(0, -0.10, 0.0), bevel=0.025, mat=M["dark"])
    for sx in (-1.0, 1.0):
        # Huge rocket silo cylinder
        add_cyl(f"silo_{sx}", 0.16, 0.14, 0.72, segs=12, loc=(sx * 0.30, -0.24, 0.12), rot=(-28, 0, sx * 10), mat=M["accent"])
        add_cyl(f"cap_{sx}", 0.14, 0.07, 0.16, segs=12, loc=(sx * 0.33, -0.08, 0.48), rot=(-28, 0, sx * 10), mat=M["gold"])
        add_cyl(f"bell_{sx}", 0.18, 0.12, 0.22, segs=12, loc=(sx * 0.27, -0.44, -0.24), rot=(-28, 0, sx * 10), mat=M["dark"])
        add_cyl(f"glow_{sx}", 0.14, 0.14, 0.05, segs=12, loc=(sx * 0.26, -0.48, -0.32), rot=(-28, 0, sx * 10), mat=M["glow"])
    export_glb("booster_assault.glb")


# ==================== MELEE WEAPONS (origin at right hand, points toward +Y) ====================

def build_melee_pulse_blade():
    reset_scene()
    M = init_mats()
    # Chunky forearm emitter + broad glowing plasma greatsword!
    add_box("gauntlet", (0.16, 0.34, 0.16), loc=(0, 0.08, 0), bevel=0.02, mat=M["dark"])
    add_box("guard", (0.24, 0.08, 0.22), loc=(0, 0.26, 0), bevel=0.015, mat=M["accent"])
    add_box("spine", (0.05, 0.85, 0.06), loc=(0, 0.68, 0), bevel=0.008, mat=M["base"], taper_y=0.45)
    add_box("blade", (0.032, 1.15, 0.20), loc=(0, 0.84, 0), bevel=0.006, mat=M["glow"], taper_y=0.25)
    export_glb("melee_pulse_blade.glb")


def build_melee_pile_bunker():
    reset_scene()
    M = init_mats()
    # ICONIC AC6 ASHMEAD PILE BUNKER armored hydraulic cannon breech!
    add_box("breech", (0.26, 0.68, 0.28), loc=(0, 0.16, 0), bevel=0.025, mat=M["dark"])
    add_box("shroud", (0.30, 0.44, 0.22), loc=(0, 0.24, 0.04), bevel=0.02, mat=M["accent"])
    add_box("hazard_clamp", (0.32, 0.14, 0.32), loc=(0, 0.42, 0), bevel=0.015, mat=M["gold"])
    for sx in (-1.0, 1.0):
        add_cyl(f"piston_cyl_{sx}", 0.045, 0.045, 0.50, segs=8, loc=(sx * 0.16, 0.14, -0.05), rot=(90, 0, 0), mat=M["steel"])
    export_glb("melee_pile_bunker.glb")


def build_pile_spike():
    reset_scene()
    M = init_mats()
    # Extendable giant steel hydraulic stake!
    add_cyl("stake", 0.085, 0.012, 0.92, segs=8, loc=(0, 0.46, 0), rot=(-90, 0, 0), bevel=0.005, mat=M["steel"])
    add_cyl("collar", 0.105, 0.105, 0.12, segs=8, loc=(0, 0.06, 0), rot=(-90, 0, 0), mat=M["gold"])
    export_glb("pile_spike.glb")


def build_melee_laser_whip():
    reset_scene()
    M = init_mats()
    # Plasma whip projector + twin glowing arc emitters!
    add_cyl("emitter", 0.10, 0.08, 0.34, segs=10, loc=(0, 0.12, 0), rot=(-90, 0, 0), mat=M["dark"])
    add_cyl("coil", 0.12, 0.12, 0.10, segs=10, loc=(0, 0.26, 0), rot=(-90, 0, 0), mat=M["gold"])
    # Curved glowing energy lash
    for i in range(5):
        y = 0.40 + i * 0.22
        x = math.sin(i * 0.65) * 0.18
        add_box(f"lash_{i}", (0.045, 0.24, 0.045), loc=(x, y, 0), rot=(0, 0, -math.cos(i * 0.65) * 28), bevel=0.008, mat=M["glow"])
    export_glb("melee_laser_whip.glb")


# ==================== LEFT-SHOULDER FIRE-CONTROL PODS (points toward +Y) ====================

def build_pod_pulse():
    reset_scene()
    M = init_mats()
    add_box("mount", (0.20, 0.36, 0.18), loc=(0, 0.04, 0), bevel=0.02, mat=M["dark"])
    for sx in (-0.055, 0.055):
        add_cyl(f"barrel_{sx}", 0.036, 0.032, 0.44, segs=8, loc=(sx, 0.32, 0.0), rot=(-90, 0, 0), mat=M["base"])
    add_box("cap", (0.22, 0.10, 0.08), loc=(0, 0.12, 0.10), bevel=0.01, mat=M["accent"])
    export_glb("pod_pulse.glb")


def build_pod_rail():
    reset_scene()
    M = init_mats()
    # LONG TWIN-RAIL ELECTROMAGNETIC SNIPER LANCE (1.28m!)
    add_box("breech", (0.22, 0.40, 0.20), loc=(0, -0.04, 0), bevel=0.02, mat=M["dark"])
    for sz in (-0.055, 0.055):
        add_box(f"rail_{sz}", (0.09, 1.05, 0.055), loc=(0, 0.54, sz), bevel=0.008, mat=M["base"])
    add_box("core_beam", (0.04, 0.96, 0.04), loc=(0, 0.54, 0), bevel=0.0, mat=M["glow"])
    add_box("clamp", (0.14, 0.12, 0.18), loc=(0, 0.48, 0), bevel=0.01, mat=M["gold"])
    export_glb("pod_rail.glb")


def build_pod_missile():
    reset_scene()
    M = init_mats()
    # CHUNKY 6-CELL SHOULDER MISSILE BATTERY!
    add_box("box", (0.34, 0.32, 0.28), loc=(0, 0.04, 0.04), bevel=0.025, mat=M["accent"])
    add_box("frame", (0.36, 0.06, 0.30), loc=(0, 0.18, 0.04), bevel=0.01, mat=M["dark"])
    for ix in (-0.10, 0.0, 0.10):
        for iz in (-0.02, 0.10):
            add_cyl(f"warhead_{ix}_{iz}", 0.042, 0.015, 0.10, segs=8, loc=(ix, 0.23, iz), rot=(-90, 0, 0), mat=M["gold"])
    export_glb("pod_missile.glb")


def build_pod_bazooka():
    reset_scene()
    M = init_mats()
    # HEAVY OVERSIZED RECOILLESS BAZOOKA CANNON!
    add_cyl("tube", 0.11, 0.105, 0.96, segs=12, loc=(0, 0.24, 0.02), rot=(-90, 0, 0), mat=M["dark"])
    add_cyl("muzzle", 0.14, 0.13, 0.14, segs=12, loc=(0, 0.72, 0.02), rot=(-90, 0, 0), mat=M["gold"])
    add_cyl("drum", 0.13, 0.13, 0.18, segs=10, loc=(0, 0.02, -0.09), rot=(0, 90, 0), mat=M["accent"])
    export_glb("pod_bazooka.glb")


def main():
    builders = [
        build_head_light, build_head_std, build_head_heavy,
        build_torso_light, build_torso_std, build_torso_heavy,
        build_leg_light, build_leg_std, build_leg_heavy, build_quad_chassis_heavy,
        build_booster_std, build_booster_quick, build_booster_assault,
        build_melee_pulse_blade, build_melee_pile_bunker, build_pile_spike, build_melee_laser_whip,
        build_pod_pulse, build_pod_rail, build_pod_missile, build_pod_bazooka,
    ]
    for fn in builders:
        fn()
    print(f"All {len(builders)} cyber-mech low-poly GLB assets built in {OUT_DIR}")


if __name__ == "__main__":
    main()
