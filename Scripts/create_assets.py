# Creates CargoTubeNetwork's editor assets. Re-runnable: existing assets are reused and their
# properties re-applied. Run through the Python commandlet (Scripts/create_assets.ps1), after
# the editor target is built and Art/build_tube_mesh.py has written Art/Export/*.fbx.
# The very first run logs Plugin_Missing_GameFeatureData and may exit 1 (the plugin registers
# before this script runs); a second run confirms "transitioned successfully ... Active".
import json
import math
import os
import re

import unreal

MOD = "CargoTubeNetwork"
ROOT = f"/{MOD}"
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXPORT = os.path.join(REPO, "Art", "Export")
MODELS = os.path.join(REPO, "Art", "Models", "Export")   # art thread's models (read-only here), see Art/Models/IMPORT.md
CONSTANTS = os.path.join(REPO, "Source", MOD, "Public", "CargoTubeConstants.h")

DISPLAY_NAME = "Cargo Tube"
DESCRIPTION = ("Greybox prototype of the CargoTube Network tube: a 16 m dual-lane tube for cargo pods.\n"
               "Connects only to other cargo tubes. Carries nothing yet.")

VANILLA_HOLO = "/Game/FactoryGame/Buildable/Factory/-Shared/Holo_PipeHyper.Holo_PipeHyper_C"
VANILLA_DESC = "/Game/FactoryGame/Buildable/Factory/PipeHyper/Desc_PipeHyper.Desc_PipeHyper_C"
VANILLA_RECIPE = "/Game/FactoryGame/Recipes/Buildings/Recipe_PipeHyper.Recipe_PipeHyper_C"
VANILLA_ICON = "/Game/FactoryGame/Buildable/Factory/PipeHyper/UI/HyperTube_256.HyperTube_256"
EM_CONTROL_ROD = "/Game/FactoryGame/Resource/Parts/ElectromagneticControlRod/Desc_ElectromagneticControlRod.Desc_ElectromagneticControlRod_C"

lib = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
mel = unreal.MaterialEditingLibrary


def log(msg):
    unreal.log(f"CTN: {msg}")


def constant(name):
    """Evaluates `constexpr float Name = <expr>;` from CargoTubeConstants.h (numbers, names, * / + -)."""
    text = open(CONSTANTS, encoding="utf-8").read()
    expr = re.search(r"\b" + name + r"\s*=\s*([^;]+);", text).group(1)
    expr = re.sub(r"(\d+\.?\d*)f\b", r"\1", expr)
    return float(eval(re.sub(r"[A-Za-z_]\w*", lambda m: repr(constant(m.group(0))), expr)))


def find(path):
    """Existing asset or None. does_asset_exist alone misses unscanned plugin content."""
    name = path.rsplit("/", 1)[1]
    asset = lib.load_asset(path) if lib.does_asset_exist(path) else None
    return asset or unreal.load_object(None, f"{path}.{name}")


def create_blueprint(name, parent):
    bp = find(f"{ROOT}/{name}")
    if bp is not None:
        return bp
    factory = unreal.BlueprintFactory()
    factory.set_editor_property("parent_class", parent)
    return tools.create_asset(name, ROOT, None, factory)


def cdo(bp):
    return unreal.get_default_object(bp.generated_class())


def set_props(obj, props):
    for key, value in props.items():
        try:
            obj.set_editor_property(key, value)
        except Exception as e:  # report and keep going so one bad name doesn't hide the rest
            unreal.log_error(f"CTN: could not set {obj.get_name()}.{key}: {e}")


def save(asset):
    lib.save_loaded_asset(asset, only_if_is_dirty=False)


def add_box_collision(m, center=None, size=None, boxes=None):
    """Simple box collision, from the mesh bounds unless center/size (cm) are given. `boxes` holds
    (center, size) or (center, size, (roll, pitch, yaw)) tuples, sizes being full extents. Without any
    collision nothing can hit or even detect the building (other holograms' clearance checks, the
    player), and pipe spline collision is built from the segment mesh's simple collision."""
    ok = -1
    if boxes is None and center is not None:
        boxes = [(center, size)]
    if boxes is None:
        try:
            unreal.EditorStaticMeshLibrary.remove_collisions(m)
            ok = unreal.EditorStaticMeshLibrary.add_simple_collisions(m, unreal.ScriptingCollisionShapeType.BOX)
        except Exception as e:
            unreal.log_warning(f"CTN: EditorStaticMeshLibrary collision failed on {m.get_name()}: {e}")
    if ok < 0:   # explicit boxes, or the editor helper is unavailable in the commandlet: write the elements directly
        b = m.get_bounding_box()
        elems = []
        for spec in boxes or [(None, None)]:
            c, sz = spec[0], spec[1]
            box = unreal.KBoxElem()
            if len(spec) > 2:   # optional (roll, pitch, yaw) in degrees
                rot = unreal.Rotator()
                rot.roll, rot.pitch, rot.yaw = spec[2]
                box.set_editor_property("rotation", rot)
            box.set_editor_property("center", unreal.Vector(*c) if c is not None else (b.min + b.max) * 0.5)
            sz = unreal.Vector(*sz) if sz is not None else b.max - b.min
            box.set_editor_property("x", sz.x)
            box.set_editor_property("y", sz.y)
            box.set_editor_property("z", sz.z)
            elems.append(box)
        setup = m.get_editor_property("body_setup")
        geom = setup.get_editor_property("agg_geom")
        geom.set_editor_property("box_elems", elems)
        setup.set_editor_property("agg_geom", geom)
    n = len(m.get_editor_property("body_setup").get_editor_property("agg_geom").get_editor_property("box_elems"))
    log(f"{m.get_name()}: {n} box collision element(s)")
    save(m)


unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous([ROOT], True)
DIAMETER = constant("OuterDiameterCm")
SEGMENT = constant("MeshSegmentLengthCm")

# --- Game feature data: must be named exactly like the plugin, in the content root -----------
if find(f"{ROOT}/{MOD}") is None:
    gfd_cls = unreal.load_class(None, "/Script/FactoryGame.FGGameFeatureData")
    f = unreal.DataAssetFactory()
    f.set_editor_property("data_asset_class", gfd_cls)
    save(tools.create_asset(MOD, ROOT, gfd_cls, f))
    log("saved game feature data")


# --- Mesh ------------------------------------------------------------------------------------
def fbx_options(scale):
    ui = unreal.FbxImportUI()
    ui.set_editor_property("import_mesh", True)
    ui.set_editor_property("import_as_skeletal", False)
    ui.set_editor_property("import_materials", False)
    ui.set_editor_property("import_textures", False)
    ui.set_editor_property("mesh_type_to_import", unreal.FBXImportType.FBXIT_STATIC_MESH)
    data = ui.get_editor_property("static_mesh_import_data")
    data.set_editor_property("combine_meshes", True)
    data.set_editor_property("auto_generate_collision", False)
    data.set_editor_property("generate_lightmap_u_vs", False)
    data.set_editor_property("import_uniform_scale", scale)
    return ui


def import_mesh(name, scale=1.0, src_dir=EXPORT, asset_name=None):
    asset_name = asset_name or name
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", os.path.join(src_dir, f"{name}.fbx"))
    task.set_editor_property("destination_path", f"{ROOT}/Mesh")
    task.set_editor_property("destination_name", asset_name)
    task.set_editor_property("automated", True)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("save", True)
    task.set_editor_property("options", fbx_options(scale))
    tools.import_asset_tasks([task])
    return find(f"{ROOT}/Mesh/{asset_name}")


# --- Materials: one per shared art slot (CT_*), plus the plain greybox one --------------------
# Simple constant materials, usable on spline meshes and instanced meshes (pipes use both).
SLOT_LOOKS = {   # slot: (rgb linear, metallic, roughness)  -- see Art/Models/IMPORT.md
    "CT_Paint_Orange": ((0.85, 0.27, 0.03), 0.3, 0.45),
    "CT_Paint_Light": ((0.50, 0.52, 0.55), 0.2, 0.5),
    "CT_Steel_Dark": ((0.06, 0.07, 0.08), 0.6, 0.5),
    "CT_Steel": ((0.55, 0.57, 0.6), 0.9, 0.35),
    "CT_Concrete": ((0.33, 0.33, 0.31), 0.0, 0.9),
    "CT_Rubber": ((0.02, 0.02, 0.02), 0.0, 0.85),
    "CT_Hazard": ((0.9, 0.6, 0.02), 0.1, 0.5),
    "CT_Glass": ((0.6, 0.8, 0.9), 0.0, 0.05),
    "CT_Emissive": ((0.3, 0.7, 1.0), 0.0, 0.4),
    "CT_Fluid": ((0.03, 0.32, 0.55), 0.0, 0.08),   # liquid behind glass on the fluid station, module and pod
}


# Paint slots that follow the colour gun: the buildable hands the swatch to its mesh components as custom
# primitive data (primary colour in floats 0-2, secondary in 3-5; lightweight instances get the same values
# as per-instance custom data). Same graph as AdvancedFluidBuffer's swatch master.
SWATCH_SLOTS = {"CT_Paint_Orange": 0, "CT_Paint_Light": 3}


# --- Surface wear (user request 2026-11-23: flat colours looked fake) ---------------------------------------------
# Art/Models/build_cargotube_models.py writes T_CT_Grime.png (R blotches, G vertical rain streaks, B speckle) and
# renders its previews with the same recipe, so keep these numbers in step with GRIME_* there. Sampled world-space
# triplanar, so it needs no UVs, tiles every GRIME_TILE_CM on every mesh, and follows bent tube instances.
GRIME_PNG = os.path.join(REPO, "Art", "Models", "Textures", "T_CT_Grime.png")
GRIME_TILE_CM = 400.0
GRIME_RGB = (0.16, 0.14, 0.11)
GRIME_AMOUNT = {"CT_Paint_Orange": 0.55, "CT_Paint_Light": 0.45, "CT_Steel": 0.45, "CT_Steel_Dark": 0.5,
                "CT_Concrete": 0.7, "CT_Rubber": 0.25, "CT_Hazard": 0.5}
GRIME_HLSL = """
float3 n = abs(N); n = n * n * n * n; n /= (n.x + n.y + n.z + 1e-5);
float3 p = P * S;
float4 g = Texture2DSample(Tex, TexSampler, float2(p.y, -p.z)) * n.x
         + Texture2DSample(Tex, TexSampler, float2(p.x, -p.z)) * n.y
         + Texture2DSample(Tex, TexSampler, p.xy) * n.z;
float dirt = saturate(g.r * 0.65 + g.g * (1 - abs(N.z)) * 0.7) * A;
float3 c = lerp(C, G, dirt) * (0.9 + 0.2 * g.b);
return float4(c, saturate(R + dirt * 0.3 + (g.b - 0.5) * 0.12));
"""


def import_mask_texture(path, name):
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", path)
    task.set_editor_property("destination_path", f"{ROOT}/Textures")
    task.set_editor_property("destination_name", name)
    task.set_editor_property("automated", True)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("save", True)
    tools.import_asset_tasks([task])
    t = find(f"{ROOT}/Textures/{name}")
    if t is None:
        unreal.log_error(f"CTN: could not import {path}")
        return None
    set_props(t, {"srgb": False, "compression_settings": unreal.TextureCompressionSettings.TC_MASKS})
    save(t)
    return t


GRIME_TEX = import_mask_texture(GRIME_PNG, "T_CT_Grime") if os.path.exists(GRIME_PNG) else None
if GRIME_TEX is None:
    unreal.log_warning(f"CTN: no {GRIME_PNG}; materials stay flat (run the art build first)")


def add_grime(m, col, roughness, amount):
    """Returns (base colour, roughness) outputs with world-space triplanar wear applied to col (see above)."""
    custom = mel.create_material_expression(m, unreal.MaterialExpressionCustom, -700, -300)
    custom.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT4)
    custom.set_editor_property("description", "CargoTubeGrime")
    custom.set_editor_property("code", GRIME_HLSL)
    names = ["C", "R", "A", "G", "S", "P", "N", "Tex"]
    inputs = []
    for n in names:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", n)
        inputs.append(ci)
    custom.set_editor_property("inputs", inputs)
    srcs = [col]
    for i, v in enumerate((roughness, amount)):
        k = mel.create_material_expression(m, unreal.MaterialExpressionConstant, -1000, -500 + i * 80)
        k.set_editor_property("r", v)
        srcs.append(k)
    g = mel.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -1000, -340)
    g.set_editor_property("constant", unreal.LinearColor(*GRIME_RGB, 1.0))
    sc = mel.create_material_expression(m, unreal.MaterialExpressionConstant, -1000, -260)
    sc.set_editor_property("r", 1.0 / GRIME_TILE_CM)
    srcs += [g, sc,
             mel.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1000, -180),
             mel.create_material_expression(m, unreal.MaterialExpressionVertexNormalWS, -1000, -100)]
    tex = mel.create_material_expression(m, unreal.MaterialExpressionTextureObject, -1000, -20)
    tex.set_editor_property("texture", GRIME_TEX)
    tex.set_editor_property("sampler_type", unreal.MaterialSamplerType.SAMPLERTYPE_MASKS)
    srcs.append(tex)
    for src, pin in zip(srcs, names):
        if not mel.connect_material_expressions(src, "", custom, pin):
            unreal.log_error(f"CTN: {m.get_name()}: could not link grime input {pin}")
    rgb = mel.create_material_expression(m, unreal.MaterialExpressionComponentMask, -450, -300)
    for c, on in zip("rgba", (True, True, True, False)):
        rgb.set_editor_property(c, on)
    a = mel.create_material_expression(m, unreal.MaterialExpressionComponentMask, -450, -200)
    for c, on in zip("rgba", (False, False, False, True)):
        a.set_editor_property(c, on)
    mel.connect_material_expressions(custom, "", rgb, "")
    mel.connect_material_expressions(custom, "", a, "")
    return rgb, a


def swatch_color(m, rgb, first_index):
    channels = []
    for i, c in enumerate("RGB"):
        p = mel.create_material_expression(m, unreal.MaterialExpressionScalarParameter, -1300, i * 110)
        p.set_editor_property("parameter_name", f"Swatch_{c}")
        p.set_editor_property("default_value", rgb[i])
        p.set_editor_property("use_custom_primitive_data", True)
        p.set_editor_property("primitive_data_index", first_index + i)
        channels.append(p)
    rg = mel.create_material_expression(m, unreal.MaterialExpressionAppendVector, -1050, 0)
    mel.connect_material_expressions(channels[0], "", rg, "A")
    mel.connect_material_expressions(channels[1], "", rg, "B")
    rgb3 = mel.create_material_expression(m, unreal.MaterialExpressionAppendVector, -900, 50)
    mel.connect_material_expressions(rg, "", rgb3, "A")
    mel.connect_material_expressions(channels[2], "", rgb3, "B")
    per_instance = mel.create_material_expression(m, unreal.MaterialExpressionPerInstanceCustomData3Vector, -720, 50)
    per_instance.set_editor_property("data_index", first_index)
    if not any(mel.connect_material_expressions(rgb3, "", per_instance, pin) for pin in ("DefaultValue", "Default Value", "InputDefaultValue")):
        unreal.log_error("CTN: could not link the per-instance swatch default input")
    return per_instance


# --- Spline bending, the vanilla way ---------------------------------------------------------------------------
# Built tubes are lightweight instances: one rigid copy of the 1 m segment per mesh length, framed on its chord
# (FGSplineMeshGenerationLibrary::BuildLightweightSplineMeshes). Vanilla pipes, hypertubes and belts bend those
# copies in their master materials: the builder writes the piece's segment into per-instance custom data from
# mSplineInstanceStartDataIndex (20): start pos, start tangent, end pos, end tangent (floats +0/+3/+6/+9, read
# from MI_HyperTube's StartPosId/StartTangentID/EndPosID/EndTangent, 2026-11-22). Without this the pieces stay
# straight and a 16 m tube shows steps on the outside of every bend.
# Same maths as USplineMeshComponent (forward = X, up = instance Z). Off for anything that is not a lightweight
# instance (hologram spline meshes, the pod, the station): their per-instance data reads 0.
SPLINE_DATA_INDEX = 20
# End twist (2026-11-26): ACargoTubeBuildable::SetupAbstractInstances appends each piece's cross-section roll (radians)
# at its start and end as custom floats 33 / 34, after vanilla's 33. The frame below is rolled by them about X (same
# formula as ACargoTubeBuildable::RollUp), so a tube end matches a rolled junction port and eases back to world up.
SPLINE_ROLL_INDEX = 33
# P0/T0/P1/T1 are WORLD space (game log 2026-11-22: piece 0 of a tube carries the actor's world location, piece 1
# that plus the piece's offset). The first version treated them as instance-local and transformed the result to
# world, which pushed every piece away by its own world position: tubes vanished, distance-field shadows (no WPO)
# stayed. So: build the bent vertex in world space from the segment and return its offset from W, the vertex's
# world position before any material offset. The instance transform then only matters for P (mesh-local).
SPLINE_BEND_HLSL = """
if (dot(T0, T0) < 1.0 && dot(T1, T1) < 1.0) return float3(0, 0, 0);
float t = saturate(P.x / L);
float t2 = t * t;
float t3 = t2 * t;
float3 pos = (2*t3 - 3*t2 + 1) * P0 + (t3 - 2*t2 + t) * T0 + (-2*t3 + 3*t2) * P1 + (t3 - t2) * T1;
float3 dir = (6*t2 - 6*t) * P0 + (3*t2 - 4*t + 1) * T0 + (-6*t2 + 6*t) * P1 + (3*t2 - 2*t) * T1;
float3 X = normalize(dir);
float3 Y = cross(float3(0, 0, 1), X);
Y = dot(Y, Y) < 1e-4 ? float3(0, 1, 0) : normalize(Y);
float3 Z = cross(X, Y);
float r = lerp(R0, R1, t);
float cr = cos(r);
float sr = sin(r);
float3 Yr = Y * cr + Z * sr;
float3 Zr = Z * cr - Y * sr;
return pos + Yr * P.y + Zr * P.z - W;
"""


def add_instanced_spline_bend(m, mesh_length):
    """Wires World Position Offset to bend lightweight instances along their spline segment (see above)."""
    pos = mel.create_material_expression(m, unreal.MaterialExpressionPreSkinnedPosition, -1300, 900)
    data = []
    for i in range(4):
        d = mel.create_material_expression(m, unreal.MaterialExpressionPerInstanceCustomData3Vector, -1300, 1000 + i * 110)
        d.set_editor_property("data_index", SPLINE_DATA_INDEX + i * 3)
        data.append(d)
    custom = mel.create_material_expression(m, unreal.MaterialExpressionCustom, -900, 1000)
    custom.set_editor_property("output_type", unreal.CustomMaterialOutputType.CMOT_FLOAT3)
    custom.set_editor_property("description", "CargoTubeSplineBend")
    custom.set_editor_property("code", SPLINE_BEND_HLSL)
    rolls = []
    for i in range(2):
        r = mel.create_material_expression(m, unreal.MaterialExpressionPerInstanceCustomData, -1300, 1450 + i * 110)
        r.set_editor_property("data_index", SPLINE_ROLL_INDEX + i)
        rolls.append(r)
    names = ["P", "W", "P0", "T0", "P1", "T1", "L", "R0", "R1"]
    inputs = []
    for n in names:
        ci = unreal.CustomInput()
        ci.set_editor_property("input_name", n)
        inputs.append(ci)
    custom.set_editor_property("inputs", inputs)
    length = mel.create_material_expression(m, unreal.MaterialExpressionConstant, -1100, 1500)
    length.set_editor_property("r", mesh_length)
    world = mel.create_material_expression(m, unreal.MaterialExpressionWorldPosition, -1300, 800)
    world.set_editor_property("world_position_shader_offset", unreal.WorldPositionIncludedOffsets.WPT_EXCLUDE_ALL_SHADER_OFFSETS)
    for src, pin in zip([pos, world] + data + [length] + rolls, names):
        if not mel.connect_material_expressions(src, "", custom, pin):
            unreal.log_error(f"CTN: {m.get_name()}: could not link spline bend input {pin}")
    mel.connect_material_property(custom, "", unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)   # already world space


def make_material(name, rgb, metallic, roughness, glass=False, emissive=False, swatch_index=None):
    path = f"{ROOT}/Materials/{name}"
    m = find(path)
    if m is None:
        m = tools.create_asset(name, f"{ROOT}/Materials", unreal.Material, unreal.MaterialFactoryNew())
    else:
        mel.delete_all_material_expressions(m)
    if swatch_index is not None:
        col = swatch_color(m, rgb, swatch_index)
    else:
        col = mel.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -400, 0)
        col.set_editor_property("constant", unreal.LinearColor(*rgb, 1.0))
    slot = name[2:] if name.startswith("M_") else name
    grime = GRIME_TEX is not None and not glass and not emissive and slot in GRIME_AMOUNT
    if grime:
        base, rough_out = add_grime(m, col, roughness, GRIME_AMOUNT[slot])
        mel.connect_material_property(base, "", unreal.MaterialProperty.MP_BASE_COLOR)
        mel.connect_material_property(rough_out, "", unreal.MaterialProperty.MP_ROUGHNESS)
    else:
        mel.connect_material_property(col, "", unreal.MaterialProperty.MP_BASE_COLOR)
    if emissive:
        glow = mel.create_material_expression(m, unreal.MaterialExpressionMultiply, -200, 100)
        glow.set_editor_property("const_b", 4.0)
        mel.connect_material_expressions(col, "", glow, "A")
        mel.connect_material_property(glow, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    for value, prop, y in ((metallic, unreal.MaterialProperty.MP_METALLIC, 200), (roughness, unreal.MaterialProperty.MP_ROUGHNESS, 350)):
        if grime and prop == unreal.MaterialProperty.MP_ROUGHNESS:
            continue
        k = mel.create_material_expression(m, unreal.MaterialExpressionConstant, -400, y)
        k.set_editor_property("r", value)
        mel.connect_material_property(k, "", prop)
    props = {"used_with_spline_meshes": True, "used_with_instanced_static_meshes": True, "two_sided": glass}
    if glass:
        props["blend_mode"] = unreal.BlendMode.BLEND_TRANSLUCENT
        a = mel.create_material_expression(m, unreal.MaterialExpressionConstant, -400, 500)
        a.set_editor_property("r", 0.08)   # 0.25 read as frosted in game (2026-11-20)
        mel.connect_material_property(a, "", unreal.MaterialProperty.MP_OPACITY)
    add_instanced_spline_bend(m, constant("MeshSegmentLengthCm"))
    set_props(m, props)
    mel.recompile_material(m)
    save(m)
    return m


def make_paint_glow_material(name, rgb, swatch_index, strength=4.0):
    """Emissive that takes its hue from a swatch colour (user decision 2026-11-22: the tube's rail lights follow
    the SECONDARY colour). The colour is scaled so its brightest channel is 1 before the glow multiplier, so a
    dark swatch still gives a bright light of that hue; pure black turns the lights off."""
    path = f"{ROOT}/Materials/{name}"
    m = find(path)
    if m is None:
        m = tools.create_asset(name, f"{ROOT}/Materials", unreal.Material, unreal.MaterialFactoryNew())
    else:
        mel.delete_all_material_expressions(m)
    col = swatch_color(m, rgb, swatch_index)
    masks = []
    for i, c in enumerate("rgb"):
        k = mel.create_material_expression(m, unreal.MaterialExpressionComponentMask, -550, 300 + i * 90)
        for ch in "rgba":
            k.set_editor_property(ch, ch == c)
        mel.connect_material_expressions(col, "", k, "")
        masks.append(k)
    max_rg = mel.create_material_expression(m, unreal.MaterialExpressionMax, -420, 330)
    mel.connect_material_expressions(masks[0], "", max_rg, "A")
    mel.connect_material_expressions(masks[1], "", max_rg, "B")
    max_rgb = mel.create_material_expression(m, unreal.MaterialExpressionMax, -320, 380)
    mel.connect_material_expressions(max_rg, "", max_rgb, "A")
    mel.connect_material_expressions(masks[2], "", max_rgb, "B")
    floor = mel.create_material_expression(m, unreal.MaterialExpressionMax, -220, 400)
    floor.set_editor_property("const_b", 0.02)
    mel.connect_material_expressions(max_rgb, "", floor, "A")
    norm = mel.create_material_expression(m, unreal.MaterialExpressionDivide, -120, 200)
    mel.connect_material_expressions(col, "", norm, "A")
    mel.connect_material_expressions(floor, "", norm, "B")
    glow = mel.create_material_expression(m, unreal.MaterialExpressionMultiply, -20, 200)
    glow.set_editor_property("const_b", strength)
    mel.connect_material_expressions(norm, "", glow, "A")
    mel.connect_material_property(norm, "", unreal.MaterialProperty.MP_BASE_COLOR)
    mel.connect_material_property(glow, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    for value, prop, y in ((0.0, unreal.MaterialProperty.MP_METALLIC, 600), (0.4, unreal.MaterialProperty.MP_ROUGHNESS, 700)):
        k = mel.create_material_expression(m, unreal.MaterialExpressionConstant, -400, y)
        k.set_editor_property("r", value)
        mel.connect_material_property(k, "", prop)
    add_instanced_spline_bend(m, constant("MeshSegmentLengthCm"))
    set_props(m, {"used_with_spline_meshes": True, "used_with_instanced_static_meshes": True})
    mel.recompile_material(m)
    save(m)
    return m


mat = make_material("M_CargoTube_Greybox", (0.32, 0.34, 0.37), 0.5, 0.45)
SLOT_MATS = {slot: make_material(f"M_{slot}", *look, glass=slot == "CT_Glass", emissive=slot == "CT_Emissive",
                                 swatch_index=SWATCH_SLOTS.get(slot))
             for slot, look in SLOT_LOOKS.items()}


def apply_slot_materials(m):
    """Assigns M_<slot> by slot name; Blender joins can leave '.001'-style suffixes, so match by prefix."""
    unknown = []
    for i, slot in enumerate(m.get_editor_property("static_materials")):
        name = str(slot.get_editor_property("material_slot_name"))
        key = max((k for k in SLOT_MATS if name.startswith(k)), key=len, default=None)
        if key is None:
            unknown.append(name)
            m.set_material(i, mat)
        else:
            m.set_material(i, SLOT_MATS[key])
    if unknown:
        unreal.log_warning(f"CTN: {m.get_name()} has slots with no CT_* material: {unknown}")
    save(m)


MANIFEST = json.load(open(os.path.join(MODELS, "manifest.json"), encoding="utf-8"))["meshes"]


# --- LODs: auto-reduced copies of each heavy art mesh (user request 2026-11-23, far tubes cost full detail) -----
# (fraction of LOD0 triangles, screen size). None of the meshes are Nanite, so these are what the game draws at
# range. The reduction keeps the vertex frame, so the tube's spline bend (WPO from per-instance data) still works,
# and the sections keep their slot materials. Thin parts (glow strips, lattice) may drop out at LOD2+, by design.
LOD_STEPS = [(1.0, 1.0), (0.5, 0.5), (0.2, 0.2), (0.06, 0.07)]
LOD_MIN_TRIANGLES = 1000   # below this the mesh is cheap enough as is (the support pole is 212)


def add_lods(m, triangles):
    if triangles < LOD_MIN_TRIANGLES:
        log(f"{m.get_name()}: {triangles} triangles, no LODs")
        return
    opts = unreal.StaticMeshReductionOptions()
    opts.set_editor_property("auto_compute_lod_screen_size", False)
    steps = []
    for pct, screen in LOD_STEPS:
        st = unreal.StaticMeshReductionSettings()
        st.set_editor_property("percent_triangles", pct)
        st.set_editor_property("screen_size", screen)
        steps.append(st)
    opts.set_editor_property("reduction_settings", steps)
    # No editor subsystems in the -run=pythonscript commandlet; SetLODs keeps no state, so its CDO works there.
    sub = unreal.get_editor_subsystem(unreal.StaticMeshEditorSubsystem) or unreal.get_default_object(unreal.StaticMeshEditorSubsystem)
    n = sub.set_lods(m, opts)
    if n != len(LOD_STEPS):
        unreal.log_error(f"CTN: {m.get_name()} got {n} LOD(s), wanted {len(LOD_STEPS)} (mesh reduction plugin missing?)")
    else:
        log(f"{m.get_name()}: {triangles} triangles, {n} LODs at " + ", ".join(f"{int(p * 100)}%" for p, _ in LOD_STEPS))


def art_mesh(src, asset_name):
    """Imports an art FBX (Art/Models/Export) as /CargoTubeNetwork/Mesh/<asset_name>, checks it against
    manifest.json (size, and Y not mirrored), and gives it the slot materials. Deletes any existing
    asset first, because a reimport keeps the old import scale."""
    if find(f"{ROOT}/Mesh/{asset_name}") is not None:
        lib.delete_asset(f"{ROOT}/Mesh/{asset_name}")
    # Since art commit c8fb739 the art thread exports pre-mirrored on Y for UE, so import its FBX as is.
    # (bc5a650 imported Art/Export/Art_*.fbx from Art/mirror_art_for_ue.py instead; that step is retired.)
    m = import_mesh(src, src_dir=MODELS, asset_name=asset_name)
    b = m.get_bounding_box()
    want_min, want_max = MANIFEST[src]["bounds_min_cm"], MANIFEST[src]["bounds_max_cm"]
    got_min, got_max = (b.min.x, b.min.y, b.min.z), (b.max.x, b.max.y, b.max.z)
    off = max(abs(g - w) for g, w in zip(got_min + got_max, want_min + want_max))
    mirrored_y = abs(got_min[1] + want_max[1]) < 3 and abs(got_max[1] + want_min[1]) < 3 and abs(want_min[1] + want_max[1]) > 10
    log(f"{asset_name} <- {src}: bounds {tuple(round(v) for v in got_min)}..{tuple(round(v) for v in got_max)}, "
        f"manifest {tuple(want_min)}..{tuple(want_max)}, max deviation {off:.1f} cm, "
        f"sockets {[s.get_editor_property('socket_name') for s in m.get_sockets_by_tag('')] if hasattr(m, 'get_sockets_by_tag') else '?'}")
    if mirrored_y:
        unreal.log_error(f"CTN: {asset_name} came in mirrored on Y")
    elif off > 5.0:
        unreal.log_error(f"CTN: {asset_name} bounds differ from the manifest by {off:.1f} cm")
    apply_slot_materials(m)
    add_lods(m, MANIFEST[src].get("triangles", 0))
    return m


# --- Tube segment (art): 1 m along +X, tiled along the spline --------------------------------
mesh = art_mesh("SM_CargoTube_Segment", "SM_CargoTube_Segment")
ext = mesh.get_bounding_box().max - mesh.get_bounding_box().min
if abs(ext.x - SEGMENT) > 1.0 or abs(ext.z - DIAMETER) > 10.0:
    unreal.log_error(f"CTN: tube segment {ext} does not match CargoTubeConstants.h ({SEGMENT} long, {DIAMETER} across)")
# The tube's lights (glow strips on the inside and outside rods, lane lights) follow the secondary paint colour.
# Only on the segment: pods, stations and ports keep the fixed CT_Emissive (pods have no paint data at all).
TUBE_GLOW = make_paint_glow_material("M_CT_Emissive_Paint", SLOT_LOOKS["CT_Emissive"][0], swatch_index=3)
glow_slots = [i for i, s in enumerate(mesh.get_editor_property("static_materials"))
              if str(s.get_editor_property("material_slot_name")).startswith("CT_Emissive")]
for i in glow_slots:
    mesh.set_material(i, TUBE_GLOW)
log(f"SM_CargoTube_Segment: {len(glow_slots)} light slot(s) follow the secondary colour")
if not glow_slots:
    unreal.log_error("CTN: tube segment has no CT_Emissive slot for the paintable lights")
save(mesh)
# Solid box per segment for spline collision and clearance detection (the tube is a closed shell).
add_box_collision(mesh, center=(SEGMENT / 2, 0, 0), size=(SEGMENT, DIAMETER, DIAMETER))



# --- Shadow proxy: the tube casts a plain solid shadow instead of the lattice's stripes ---------
# Art/build_shadow_proxy_mesh.py writes a closed 1 m cylinder (same frame as the segment). Its material is
# masked by ShadowPassSwitch: fully cut in the main pass, solid in the shadow pass, and it bends along the
# spline like the segment. ACargoTubeBuildable::SetupAbstractInstances turns shadows off on the segment and
# adds one of these per piece (user ask 2026-11-22: "simplify the tubes shadows").
def make_shadow_only_material(name):
    path = f"{ROOT}/Materials/{name}"
    m = find(path)
    if m is None:
        m = tools.create_asset(name, f"{ROOT}/Materials", unreal.Material, unreal.MaterialFactoryNew())
    else:
        mel.delete_all_material_expressions(m)
    hide = mel.create_material_expression(m, unreal.MaterialExpressionConstant, -500, 0)
    hide.set_editor_property("r", 0.0)
    show = mel.create_material_expression(m, unreal.MaterialExpressionConstant, -500, 100)
    show.set_editor_property("r", 1.0)
    # The editor's "ShadowPassSwitch" node is the class MaterialExpressionShadowReplace (inputs Default, Shadow).
    switch = mel.create_material_expression(m, unreal.MaterialExpressionShadowReplace, -250, 0)
    if not (mel.connect_material_expressions(hide, "", switch, "Default") and mel.connect_material_expressions(show, "", switch, "Shadow")):
        unreal.log_error(f"CTN: {name}: could not wire ShadowPassSwitch")
    mel.connect_material_property(switch, "", unreal.MaterialProperty.MP_OPACITY_MASK)
    add_instanced_spline_bend(m, constant("MeshSegmentLengthCm"))
    set_props(m, {"blend_mode": unreal.BlendMode.BLEND_MASKED, "used_with_spline_meshes": True,
                  "used_with_instanced_static_meshes": True, "two_sided": True})
    mel.recompile_material(m)
    save(m)
    return m


SHADOW_MAT = make_shadow_only_material("M_CT_ShadowOnly")
if find(f"{ROOT}/Mesh/SM_CargoTube_ShadowProxy") is not None:
    lib.delete_asset(f"{ROOT}/Mesh/SM_CargoTube_ShadowProxy")   # a reimport keeps the old import scale
shadow_mesh = import_mesh("SM_CargoTube_ShadowProxy")
sext = shadow_mesh.get_bounding_box().max - shadow_mesh.get_bounding_box().min
if abs(sext.x - SEGMENT) > 1.0 or abs(sext.z - DIAMETER) > 10.0:
    unreal.log_error(f"CTN: shadow proxy {sext} does not match CargoTubeConstants.h ({SEGMENT} long, {DIAMETER} across)")
for i in range(len(shadow_mesh.get_editor_property("static_materials"))):
    shadow_mesh.set_material(i, SHADOW_MAT)
setup = shadow_mesh.get_editor_property("body_setup")   # never collides: the segment's box does that
if setup is not None:
    geom = setup.get_editor_property("agg_geom")
    for prop in ("box_elems", "sphere_elems", "sphyl_elems", "convex_elems"):
        geom.set_editor_property(prop, [])
    setup.set_editor_property("agg_geom", geom)
save(shadow_mesh)
log(f"SM_CargoTube_ShadowProxy: {sext}, material {SHADOW_MAT.get_name()}")

# The station module and junction are wired below ("Station module", "Junction"); the turnaround has no buildable yet.
for src in ("SM_CargoTube_Junction", "SM_CargoTube_JunctionBottom", "SM_CargoTube_Turnaround"):
    art_mesh(src, src)

# --- Support: our own pole, so the pipe hologram's start step (which IS the pole) works --------
# Blueprint children of the vanilla Hypertube support (building) and pipeline support (hologram),
# so all the pole behaviour is vanilla; only the heights, meshes, tilt and cost are ours.
VANILLA_SUPPORT = "/Game/FactoryGame/Buildable/Factory/PipeHyperSupport/Build_PipeHyperSupport.Build_PipeHyperSupport_C"
VANILLA_SUPPORT_HOLO = "/Game/FactoryGame/Buildable/Factory/-Shared/Holo_PipelineSupport.Holo_PipelineSupport_C"
VANILLA_SUPPORT_RECIPE = "/Game/FactoryGame/Recipes/Buildings/Recipe_PipeHyperSupport.Recipe_PipeHyperSupport_C"
SUPPORT_COST = [  # DESIGN.md "Costs"
    ("/Game/FactoryGame/Resource/Parts/SteelPlate/Desc_SteelPlate.Desc_SteelPlate_C", 2),   # Steel Beam
    ("/Game/FactoryGame/Resource/Parts/Cement/Desc_Cement.Desc_Cement_C", 4),               # Concrete
]
support_heights = [constant("SupportMinHeightCm") + i * constant("SupportHeightStepCm")
                   for i in range(int(constant("SupportVariationCount")))]
support_w = constant("SupportColumnWidthCm")
vanilla_support = unreal.get_default_object(unreal.load_class(None, VANILLA_SUPPORT))
log("vanilla support variations: " + ", ".join(
    f"{v.get_editor_property('height'):.0f}" for v in vanilla_support.get_editor_property("m_pole_variations")))

variations = []
for hgt in support_heights:
    name = f"SM_CargoTubeSupport_{int(round(hgt))}"
    if find(f"{ROOT}/Mesh/{name}") is not None:
        lib.delete_asset(f"{ROOT}/Mesh/{name}")
    col = import_mesh(name)   # Art/Export, assembled from the art pieces by Art/build_support_meshes.py
    apply_slot_materials(col)
    add_lods(col, sum(MANIFEST[p].get("triangles", 0) for p in
                      ("SM_CargoTube_SupportBase", "SM_CargoTube_SupportPole", "SM_CargoTube_SupportCradle")))
    # Collision follows the art so it can be aimed at for dismantling and walked on without invisible ledges.
    # 2026-11-23: the old boxes were a flat 18 m slab under the tube plus two straight posts at the cradle's
    # tips, so the space under the curved arms was solid and the base was a 2.5 m block.
    # Cradle extents come from the art manifest, relative to the tube centre; the rest was measured off the
    # assembled support mesh (Art/build_support_meshes.py output) and is noted where used.
    R = constant("OuterDiameterCm") / 2
    pole_top = hgt - R
    cmin, cmax = MANIFEST["SM_CargoTube_SupportCradle"]["bounds_min_cm"], MANIFEST["SM_CargoTube_SupportCradle"]["bounds_max_cm"]
    cx, cy = cmax[0] - cmin[0], cmax[1]
    boxes = [
        # Base: a stepped concrete plinth (measured: 8 m wide to 0.5 m up, 7 m to 0.8 m, 4.3 m to 1.4 m).
        ((0, 0, 25), (800, 800, 50)),
        ((0, 0, 40), (700, 700, 80)),
        ((0, 0, 70), (430, 430, 140)),
        # Pole column, base to the tube's underside.
        ((0, 0, pole_top / 2), (support_w, support_w, pole_top)),
        # Cradle foot: the block where the pole meets the cradle (measured 9 m across, cradle bottom to tube underside).
        ((0, 0, (hgt + cmin[2] + pole_top) / 2), (cx, 900, pole_top - (hgt + cmin[2]))),
    ]
    # Cradle arms: a band round the tube from its underside up to the cradle tips, 0.8 to ~9.6 m from the tube
    # centre (measured; outer edge clamped to the art's half-width), as axis-aligned boxes over arc steps.
    r_in, r_out = R, 960.0
    a_max = math.acos(min(1.0, -cmax[2] / R))
    steps = 6
    for i in range(steps):
        a, b = a_max * i / steps, a_max * (i + 1) / steps
        y_lo, y_hi = r_in * math.sin(a), min(cy, r_out * math.sin(b))
        z_lo, z_hi = -r_out * math.cos(a), min(cmax[2], -r_in * math.cos(b))
        for side in (1, -1):
            boxes.append(((0, side * (y_lo + y_hi) / 2, hgt + (z_lo + z_hi) / 2), (cx, y_hi - y_lo, z_hi - z_lo)))
    add_box_collision(col, boxes=boxes)
    # PoleVariation's fields are EditDefaultsOnly, so Python can't set them one by one; import_text can.
    top = hgt - constant("OuterDiameterCm") / 2
    v = unreal.PoleVariation()
    v.import_text(f'(StaticMesh="{col.get_path_name()}",Height={hgt},'
                  f"Clearance=(Type=CT_Default,ClearanceBox=(Min=(X={-support_w / 2},Y={-support_w / 2},Z=0),"
                  f"Max=(X={support_w / 2},Y={support_w / 2},Z={top}),IsValid=True)))")
    variations.append(v)

support_holo = create_blueprint("Holo_CargoTubeSupport", unreal.load_class(None, VANILLA_SUPPORT_HOLO))
unreal.BlueprintEditorLibrary.compile_blueprint(support_holo)
set_props(cdo(support_holo), {"m_can_adjust_vertical_angle": False})   # tilting the start folded the 16 m mesh
save(support_holo)

support_bp = create_blueprint("Build_CargoTubeSupport", unreal.load_class(None, VANILLA_SUPPORT))
unreal.BlueprintEditorLibrary.compile_blueprint(support_bp)
set_props(cdo(support_bp), {
    "m_pole_variations": variations,
    "m_hologram_class": support_holo.generated_class(),
    "m_display_name": unreal.Text("Cargo Tube Support"),
    "m_description": unreal.Text("Greybox support pole for cargo tubes. Placed automatically at the start and end of a tube."),
})
# The vanilla hypertube support's head (the clamp round a hypertube) is AFGBuildablePolePipe::mSupportMeshInstanceData,
# added on top of the pole variation mesh, and the pole hologram's "Pole Top Part" copies it. Inherited, it showed up
# as a small hypertube clamp inside the 16 m tube (2026-11-20). Our cradle is part of the variation meshes, so swap
# the head for a 1 cm cube (an empty mesh is not known to be safe in the lightweight-instance path).
top_part = import_mesh("SM_CargoTubeSupport_TopPart")
top_part.set_material(0, SLOT_MATS["CT_Steel_Dark"])
save(top_part)
sv_cdo = cdo(support_bp)
head = sv_cdo.get_editor_property("m_support_mesh_instance_data")
log(f"support head before: {head.export_text()[:240]}")
try:
    head.set_editor_property("static_mesh", top_part)
except Exception as e:   # field not editable from Python: rewrite it as text, like PoleVariation above
    log(f"support head: set_editor_property failed ({e}), using import_text")
    text = re.sub(r'StaticMesh=("[^"]*"|[^,)]*)', f'StaticMesh="{top_part.get_path_name()}"', head.export_text(), count=1)
    head.import_text(text)
sv_cdo.set_editor_property("m_support_mesh_instance_data", head)
log(f"support head after: {sv_cdo.get_editor_property('m_support_mesh_instance_data').export_text()[:240]}")
save(support_bp)
# Descriptor and recipe need the subcategory and icon, made below ("Support descriptor").

# --- Hologram: native ACargoTubeHologram, with the hypertube's build modes ---------------------
vanilla_holo = unreal.get_default_object(unreal.load_class(None, VANILLA_HOLO))
holo_bp = create_blueprint("Holo_CargoTube", unreal.load_class(None, f"/Script/{MOD}.CargoTubeHologram"))
unreal.BlueprintEditorLibrary.compile_blueprint(holo_bp)
copy = ["m_default_pipeline_wall_support_recipe",
        "m_build_mode_auto", "m_build_mode_auto2d", "m_build_mode_noodle", "m_build_mode_horz_to_vert",
        "m_build_mode_curve", "m_build_mode_straight"]
set_props(cdo(holo_bp), {p: vanilla_holo.get_editor_property(p) for p in copy})
save(holo_bp)

# --- Buildable ---------------------------------------------------------------------------------
build_bp = create_blueprint("Build_CargoTube", unreal.load_class(None, f"/Script/{MOD}.CargoTubeBuildable"))
unreal.BlueprintEditorLibrary.compile_blueprint(build_bp)
set_props(cdo(build_bp), {
    "m_mesh": mesh,
    "m_mesh_length": SEGMENT,
    "m_shadow_proxy_mesh": shadow_mesh,
    "m_hologram_class": holo_bp.generated_class(),
    "m_display_name": unreal.Text(DISPLAY_NAME),
    "m_description": unreal.Text(DESCRIPTION),
})
save(build_bp)

# --- Build menu subcategory "Cargo Tubes" under Transport ---------------------------------------
# A child of the vanilla Hypertubes subcategory, so it inherits the Transport category and the icon
# (placeholder); only the name and the position in the menu change.
VANILLA_SUBCAT = "/Game/FactoryGame/Interface/UI/InGame/BuildMenu/BuildCategories/Sub_Transport/SC_HyperTubes.SC_HyperTubes_C"
subcat_bp = create_blueprint("SC_CargoTubes", unreal.load_class(None, VANILLA_SUBCAT))
unreal.BlueprintEditorLibrary.compile_blueprint(subcat_bp)
set_props(cdo(subcat_bp), {
    "m_display_name": unreal.Text("Cargo Tubes"),
    # right after Hypertubes (read from vanilla, so reruns don't keep adding)
    "m_menu_priority": unreal.get_default_object(unreal.load_class(None, VANILLA_SUBCAT)).get_editor_property("m_menu_priority") + 0.5,
})
save(subcat_bp)
SUBCATS = [subcat_bp.generated_class()]

# --- Descriptor: in the Cargo Tubes subcategory ----------------------------------------------
vanilla_desc = unreal.get_default_object(unreal.load_class(None, VANILLA_DESC))
icon = unreal.load_asset(VANILLA_ICON)


def mod_icon(base, size):
    """/CargoTubeNetwork/Icons/<base>_<size> (Scripts/import_icons.py), or the vanilla hypertube icon until imported."""
    return find(f"{ROOT}/Icons/{base}_{size}") or icon
desc_bp = create_blueprint("Desc_CargoTube", unreal.load_class(None, "/Script/FactoryGame.FGBuildingDescriptor"))
unreal.BlueprintEditorLibrary.compile_blueprint(desc_bp)
set_props(cdo(desc_bp), {
    "m_buildable_class": build_bp.generated_class(),
    "m_display_name": unreal.Text(DISPLAY_NAME),
    "m_description": unreal.Text(DESCRIPTION),
    "m_small_icon": mod_icon("IC_CargoTube", 64),
    "m_persistent_big_icon": mod_icon("IC_CargoTube", 256),
    "m_category": vanilla_desc.get_editor_property("m_category"),
    "m_sub_categories": SUBCATS,
    "m_menu_priority": 1.0,
})
save(desc_bp)

# --- Support descriptor and recipe (the hologram's start pole) --------------------------------
support_desc = create_blueprint("Desc_CargoTubeSupport", unreal.load_class(None, "/Script/FactoryGame.FGBuildingDescriptor"))
unreal.BlueprintEditorLibrary.compile_blueprint(support_desc)
set_props(cdo(support_desc), {
    "m_buildable_class": support_bp.generated_class(),
    "m_display_name": unreal.Text("Cargo Tube Support"),
    "m_description": unreal.Text("Greybox support pole for cargo tubes."),
    "m_small_icon": mod_icon("IC_CargoTubeSupport", 64),
    "m_persistent_big_icon": mod_icon("IC_CargoTubeSupport", 256),
    "m_category": vanilla_desc.get_editor_property("m_category"),
    "m_sub_categories": SUBCATS,
    "m_menu_priority": 3.0,
})
save(support_desc)


def amount(cls, n):
    a = unreal.ItemAmount()
    a.set_editor_property("item_class", cls)
    a.set_editor_property("amount", n)
    return a


vanilla_support_recipe = unreal.get_default_object(unreal.load_class(None, VANILLA_SUPPORT_RECIPE))
support_recipe = create_blueprint("Recipe_CargoTubeSupport", unreal.load_class(None, "/Script/FactoryGame.FGRecipe"))
unreal.BlueprintEditorLibrary.compile_blueprint(support_recipe)
set_props(cdo(support_recipe), {
    "m_ingredients": [amount(unreal.load_class(None, p), n) for p, n in SUPPORT_COST],
    "m_product": [amount(support_desc.generated_class(), 1)],
    "m_produced_in": vanilla_support_recipe.get_editor_property("m_produced_in"),
    "m_manufactoring_duration": vanilla_support_recipe.get_editor_property("m_manufactoring_duration"),
})
save(support_recipe)
set_props(cdo(holo_bp), {"m_default_pipeline_support_recipe": support_recipe.generated_class()})
save(holo_bp)
sv = cdo(support_bp)
log("support: heights " + ", ".join(f"{v.get_editor_property('height'):.0f}" for v in sv.get_editor_property("m_pole_variations"))
    + f"; holo {sv.get_editor_property('m_hologram_class').get_name()}"
    + f"; tilt {cdo(support_holo).get_editor_property('m_can_adjust_vertical_angle')}"
    + "; recipe " + ", ".join(f"{i.get_editor_property('amount')}x {i.get_editor_property('item_class').get_name()}"
                              for i in cdo(support_recipe).get_editor_property('m_ingredients'))
    + f"; tube hologram support {cdo(holo_bp).get_editor_property('m_default_pipeline_support_recipe').get_name()}")

# --- Recipe: build gun, placeholder cost ---------------------------------------------------------
vanilla_recipe = unreal.get_default_object(unreal.load_class(None, VANILLA_RECIPE))
recipe_bp = create_blueprint("Recipe_CargoTube", unreal.load_class(None, "/Script/FactoryGame.FGRecipe"))
unreal.BlueprintEditorLibrary.compile_blueprint(recipe_bp)


def amount(cls, n):
    a = unreal.ItemAmount()
    a.set_editor_property("item_class", cls)
    a.set_editor_property("amount", n)
    return a


set_props(cdo(recipe_bp), {
    # Per cost unit: the Hypertube's own ingredients plus 1 Electromagnetic Control Rod (DESIGN.md
    # "Costs"). The pipe hologram multiplies a unit by length / (2 x mesh length), so with the
    # vanilla 1 m mesh segment this scales per metre exactly like a Hypertube.
    "m_ingredients": [amount(i.get_editor_property("item_class"), i.get_editor_property("amount"))
                      for i in vanilla_recipe.get_editor_property("m_ingredients")]
                     + [amount(unreal.load_class(None, EM_CONTROL_ROD), 1)],
    "m_product": [amount(desc_bp.generated_class(), 1)],
    "m_produced_in": vanilla_recipe.get_editor_property("m_produced_in"),
    "m_manufactoring_duration": vanilla_recipe.get_editor_property("m_manufactoring_duration"),
})
save(recipe_bp)

# === Step 3: station and pod (greybox) ===========================================================
STATION_FOOTPRINT = (constant("StationLengthCm"), constant("StationDepthCm"), constant("StationHeightCm"))
VANILLA_STORAGE = "/Game/FactoryGame/Buildable/Factory/StorageContainerMk1/Build_StorageContainerMk1.Build_StorageContainerMk1_C"


def checked_mesh(name, expected):
    """Imports Art/Export/<name>.fbx (Art/build_greybox_meshes.py) and checks its size."""
    if find(f"{ROOT}/Mesh/{name}") is not None:
        lib.delete_asset(f"{ROOT}/Mesh/{name}")   # a reimport would keep a stale import scale
    m = import_mesh(name)
    m.set_material(0, mat)
    save(m)
    e = m.get_bounding_box().max - m.get_bounding_box().min
    log(f"{name} size=({e.x:.0f}, {e.y:.0f}, {e.z:.0f}) expected={expected}")
    if any(abs(a - b) > 2.0 for a, b in zip((e.x, e.y, e.z), expected)):
        unreal.log_error(f"CTN: {name} has the wrong size")
    return m


# Art meshes under neutral asset names, so the next art pass swaps in without touching the Blueprints.
station_mesh = art_mesh("SM_CargoTube_StationBase", "SM_CargoTubeStation")
# Collision = the station's footprint; the clamp arms reaching round the tube stay visual.
add_box_collision(station_mesh, center=(0, 0, STATION_FOOTPRINT[2] / 2), size=STATION_FOOTPRINT)
# Clamp arms and docking collar, in the station's own frame: ACargoTubeStation::PoseClamp pitches the component
# holding this mesh (found by "StationClamp" in the mesh name) round the tube axis to follow a sloped tube.
# No collision, like the arms when they were part of the station mesh.
station_clamp_mesh = art_mesh("SM_CargoTube_StationClamp", "SM_CargoTubeStationClamp")
pod_mesh = art_mesh("SM_CargoTube_Pod", "SM_CargoPod")   # no collision: pods never collide

# Pod Blueprint: native ACargoPod with the greybox mesh.
pod_bp = create_blueprint("BP_CargoPod", unreal.load_class(None, f"/Script/{MOD}.CargoPod"))
unreal.BlueprintEditorLibrary.compile_blueprint(pod_bp)
set_props(cdo(pod_bp), {"m_pod_mesh": pod_mesh})
save(pod_bp)

# Station Blueprint: native ACargoTubeStation plus mesh and the two conveyor ports on the outer
# (+Y) face, 1 m up, facing out. Rebuilt from scratch each run so the components stay in sync.
if find(f"{ROOT}/Build_CargoTubeStation") is not None:
    lib.delete_asset(f"{ROOT}/Build_CargoTubeStation")
station_bp = create_blueprint("Build_CargoTubeStation", unreal.load_class(None, f"/Script/{MOD}.CargoTubeStation"))
sub = unreal.get_engine_subsystem(unreal.SubobjectDataSubsystem)
BFL = unreal.SubobjectDataBlueprintFunctionLibrary
root = sub.k2_gather_subobject_data_for_blueprint(station_bp)[0]


def add_component(name, cls, location=(0, 0, 0), yaw=0.0):
    handle, fail = sub.add_new_subobject(unreal.AddNewSubobjectParams(parent_handle=root, new_class=cls, blueprint_context=station_bp))
    if not BFL.is_handle_valid(handle):
        raise RuntimeError(f"adding {name} failed: {fail}")
    sub.rename_subobject(handle, unreal.Text(name))
    comp = BFL.get_object_for_blueprint(BFL.get_data(handle), station_bp)
    comp.set_editor_property("relative_location", unreal.Vector(*location))
    comp.set_editor_property("relative_rotation", unreal.Rotator(roll=0.0, pitch=0.0, yaw=yaw))
    return comp


add_component("Mesh", unreal.StaticMeshComponent).set_editor_property("static_mesh", station_mesh)
clamp_comp = add_component("Clamp", unreal.StaticMeshComponent)
clamp_comp.set_editor_property("static_mesh", station_clamp_mesh)
clamp_comp.set_editor_property("mobility", unreal.ComponentMobility.MOVABLE)   # pitched at runtime
conn_cls = unreal.load_class(None, "/Script/FactoryGame.FGFactoryConnectionComponent")
half_depth = STATION_FOOTPRINT[1] / 2
add_component("Input0", conn_cls, (0.0, half_depth, 100.0), 90.0) \
    .set_editor_property("m_direction", unreal.FactoryConnectionDirection.FCD_INPUT)
add_component("Output0", conn_cls, (0.0, half_depth, 100.0), 90.0) \
    .set_editor_property("m_direction", unreal.FactoryConnectionDirection.FCD_OUTPUT)
unreal.BlueprintEditorLibrary.compile_blueprint(station_bp)

clearance = unreal.FGClearanceData()
hx, hy, hz = STATION_FOOTPRINT[0] / 2 - 5, STATION_FOOTPRINT[1] / 2 - 5, STATION_FOOTPRINT[2] - 5
clearance.import_text(f"(Type=CT_Default,ClearanceBox=(Min=(X={-hx},Y={-hy},Z=0),Max=(X={hx},Y={hy},Z={hz}),IsValid=True))")
set_props(cdo(station_bp), {
    "m_display_name": unreal.Text("Cargo Tube Station"),
    "m_description": unreal.Text("Snaps to the side of a cargo tube, or stands on its own on legs for a tube to be run past it later. One conveyor port: an input in Supply mode, an output in Request mode.\n"
                                 "Supply: offers whatever it holds. Request: its pod fetches the chosen item from the nearest Supply "
                                 "station that has it.\nPress E to configure."),
    "m_pod_class": pod_bp.generated_class(),
    "m_clearance_data": [clearance],
})
save(station_bp)

station_desc = create_blueprint("Desc_CargoTubeStation", unreal.load_class(None, "/Script/FactoryGame.FGBuildingDescriptor"))
unreal.BlueprintEditorLibrary.compile_blueprint(station_desc)
set_props(cdo(station_desc), {
    "m_buildable_class": station_bp.generated_class(),
    "m_display_name": unreal.Text("Cargo Tube Station"),
    "m_description": unreal.Text("Greybox prototype station for the CargoTube Network."),
    "m_small_icon": mod_icon("IC_CargoTubeStation", 64),
    "m_persistent_big_icon": mod_icon("IC_CargoTubeStation", 256),
    "m_category": vanilla_desc.get_editor_property("m_category"),
    "m_sub_categories": SUBCATS,
    "m_menu_priority": 2.0,
})
save(station_desc)

STATION_COST = [  # DESIGN.md "Costs"
    ("/Game/FactoryGame/Resource/Parts/Motor/Desc_Motor.Desc_Motor_C", 2),
    ("/Game/FactoryGame/Resource/Parts/ElectromagneticControlRod/Desc_ElectromagneticControlRod.Desc_ElectromagneticControlRod_C", 5),
    ("/Game/FactoryGame/Resource/Parts/Rubber/Desc_Rubber.Desc_Rubber_C", 10),
    ("/Game/FactoryGame/Resource/Parts/ModularFrame/Desc_ModularFrame.Desc_ModularFrame_C", 10),
]
station_recipe = create_blueprint("Recipe_CargoTubeStation", unreal.load_class(None, "/Script/FactoryGame.FGRecipe"))
unreal.BlueprintEditorLibrary.compile_blueprint(station_recipe)
set_props(cdo(station_recipe), {
    "m_ingredients": [amount(unreal.load_class(None, p), n) for p, n in STATION_COST],
    "m_product": [amount(station_desc.generated_class(), 1)],
    "m_produced_in": vanilla_recipe.get_editor_property("m_produced_in"),
    "m_manufactoring_duration": vanilla_recipe.get_editor_property("m_manufactoring_duration"),
})
save(station_recipe)

# --- Station module: stackable top (native ACargoTubeStationModule; its two ports are made in C++) ----------
MODULE_FOOTPRINT = (constant("StationLengthCm"), constant("StationDepthCm"), constant("StationModuleHeightCm"))
module_mesh = art_mesh("SM_CargoTube_StationModule", "SM_CargoTube_StationModule")
add_box_collision(module_mesh, center=(0, 0, MODULE_FOOTPRINT[2] / 2), size=MODULE_FOOTPRINT)
if find(f"{ROOT}/Build_CargoTubeStationModule") is not None:
    lib.delete_asset(f"{ROOT}/Build_CargoTubeStationModule")
module_bp = create_blueprint("Build_CargoTubeStationModule", unreal.load_class(None, f"/Script/{MOD}.CargoTubeStationModule"))
root = sub.k2_gather_subobject_data_for_blueprint(module_bp)[0]
handle, fail = sub.add_new_subobject(unreal.AddNewSubobjectParams(parent_handle=root, new_class=unreal.StaticMeshComponent,
                                                                 blueprint_context=module_bp))
if not BFL.is_handle_valid(handle):
    raise RuntimeError(f"adding the module mesh failed: {fail}")
sub.rename_subobject(handle, unreal.Text("Mesh"))
BFL.get_object_for_blueprint(BFL.get_data(handle), module_bp).set_editor_property("static_mesh", module_mesh)
unreal.BlueprintEditorLibrary.compile_blueprint(module_bp)
module_clearance = unreal.FGClearanceData()
mx, my, mz = MODULE_FOOTPRINT[0] / 2 - 5, MODULE_FOOTPRINT[1] / 2 - 5, MODULE_FOOTPRINT[2] - 5
module_clearance.import_text(f"(Type=CT_Default,ClearanceBox=(Min=(X={-mx},Y={-my},Z=5),Max=(X={mx},Y={my},Z={mz}),IsValid=True))")
MODULE_TEXT = ("Stacks on a Cargo Tube Station, or on another module. No limit.\n"
               "Each module adds inventory slots, a belt input and a belt output, and one more pod for Request mode.")
set_props(cdo(module_bp), {
    "m_display_name": unreal.Text("Cargo Tube Station Module"),
    "m_description": unreal.Text(MODULE_TEXT),
    "m_clearance_data": [module_clearance],
})
save(module_bp)

module_desc = create_blueprint("Desc_CargoTubeStationModule", unreal.load_class(None, "/Script/FactoryGame.FGBuildingDescriptor"))
unreal.BlueprintEditorLibrary.compile_blueprint(module_desc)
set_props(cdo(module_desc), {
    "m_buildable_class": module_bp.generated_class(),
    "m_display_name": unreal.Text("Cargo Tube Station Module"),
    "m_description": unreal.Text(MODULE_TEXT),
    "m_small_icon": mod_icon("IC_CargoTubeStationModule", 64),
    "m_persistent_big_icon": mod_icon("IC_CargoTubeStationModule", 256),
    "m_category": vanilla_desc.get_editor_property("m_category"),
    "m_sub_categories": SUBCATS,
    "m_menu_priority": 2.5,
})
save(module_desc)

MODULE_COST = [  # DESIGN.md "Costs": half a station, without the station's motors
    ("/Game/FactoryGame/Resource/Parts/ElectromagneticControlRod/Desc_ElectromagneticControlRod.Desc_ElectromagneticControlRod_C", 2),
    ("/Game/FactoryGame/Resource/Parts/Rubber/Desc_Rubber.Desc_Rubber_C", 5),
    ("/Game/FactoryGame/Resource/Parts/ModularFrame/Desc_ModularFrame.Desc_ModularFrame_C", 5),
]
module_recipe = create_blueprint("Recipe_CargoTubeStationModule", unreal.load_class(None, "/Script/FactoryGame.FGRecipe"))
unreal.BlueprintEditorLibrary.compile_blueprint(module_recipe)
set_props(cdo(module_recipe), {
    "m_ingredients": [amount(unreal.load_class(None, p), n) for p, n in MODULE_COST],
    "m_product": [amount(module_desc.generated_class(), 1)],
    "m_produced_in": vanilla_recipe.get_editor_property("m_produced_in"),
    "m_manufactoring_duration": vanilla_recipe.get_editor_property("m_manufactoring_duration"),
})
save(module_recipe)
mb = module_mesh.get_bounding_box()
log(f"station module: mesh {mb.max - mb.min}, holo {cdo(module_bp).get_editor_property('m_hologram_class')}, recipe "
    + ", ".join(f"{i.get_editor_property('amount')}x {i.get_editor_property('item_class').get_name()}"
                for i in cdo(module_recipe).get_editor_property('m_ingredients')))

s = cdo(station_bp)
log(f"station: pod={s.get_editor_property('m_pod_class')}")
for h_ in sub.k2_gather_subobject_data_for_blueprint(station_bp):
    o = BFL.get_object_for_blueprint(BFL.get_data(h_), station_bp)
    if isinstance(o, unreal.SceneComponent):
        extra = f" dir={o.get_editor_property('m_direction')}" if o.get_class() == conn_cls else ""
        log(f"station component {o.get_name()} ({o.get_class().get_name()}) at {o.get_editor_property('relative_location')}{extra}")
log("station recipe: " + ", ".join(f"{i.get_editor_property('amount')}x {i.get_editor_property('item_class').get_name()}"
                                   for i in cdo(station_recipe).get_editor_property('m_ingredients')))

# --- Junction: 4-way intersection (native ACargoTubeJunction; its four tube ports are made in C++) ---------------
# Placed like a factory building (FGFactoryHologram, set in C++). Clearance is the housing only, so tubes can start
# right at the ports.
J_PORT = constant("JunctionPortOffsetCm")
J_Z = constant("JunctionPortHeightCm")
J_RADIUS = constant("JunctionHousingRadiusCm")
J_HEIGHT = constant("JunctionHeightCm")
junction_mesh = find(f"{ROOT}/Mesh/SM_CargoTube_Junction") or art_mesh("SM_CargoTube_Junction", "SM_CargoTube_Junction")   # reimported every run by the loop above


def junction_collision_boxes(bottom=False):
    """Hollow collision that follows the art (Art/Models build_junction / hub_body / junction_walkway), so players can
    run from a tube through the housing into any other tube (user reports 2026-11-25/26: the old solid housing block
    blocked the way in, the roof-top disk had none, and players fell into the housing). Junction-local cm. The
    housing is a round drum (J_RADIUS); every round part is a polygon slab made of bars (ngon_slab).
    - plinth: the concrete slab on the ground, 0..45;
    - walls: the drum as vertical columns, each leaving out the stretch a tube collar passes through (holes cut for
      the collar's outer radius);
    - roof: the sloped roof as thin stepped slabs (steps under 30 cm, so it can be walked up), plus the disk, mast,
      beacon and the two vents on top;
    - collars: each a hollow 16-sided shell like the built tube (ACargoTubeBuildable::AddTubeCollision: same
      thickness, flat facet on top), from inside the drum wall out to the port;
    - floor: one slab over the whole drum, top flush with the collars' floor.
    bottom=True, the bottom entry junction (art: build_junction(bottom=True)): no plinth; a bottom plate under the glass
    band with a hole of JunctionBottomHoleRadiusCm; the floor is a ring from that hole to the wall, railing round the
    hole; a fifth, vertical collar shell from the bottom plate down to the port 16 m under the crossing, and a sixth from
    the roof sleeve up to the port 16 m above it, through a hole in ceiling and roof (no beacon disk)."""
    rh, wt = J_RADIUS, constant("CollisionShellThicknessCm")
    r = DIAMETER / 2
    lo, hi = J_Z - r - 80, J_Z + r + 80              # art: glass band
    wall_top, roof_lo, roof_hi = hi + 150, hi + 120, hi + 400
    boxes = []

    def ngon_slab(vertex_r, z0, z1, n=16, centre=(0, 0)):
        # A regular n-gon (vertices at vertex_r, so it never pokes past a round part of that radius) as n/2 bars.
        ap = vertex_r * math.cos(math.pi / n)
        for k in range(n // 2):
            boxes.append(((centre[0], centre[1], (z0 + z1) / 2), (2 * ap, 2 * ap * math.tan(math.pi / n), z1 - z0),
                          (0, 0, 180 * k / (n // 2))))

    hole = constant("JunctionBottomHoleRadiusCm")
    wall_lo = lo - 60 if bottom else 45              # walls stand on the bottom plate or the plinth

    def ring_slab(r_in, r_out, z0, z1, n=48):
        # An annulus as n tangential boxes, each as wide as the outer edge needs (they overlap toward the inside).
        for k in range(n):
            t = 2 * math.pi * (k + 0.5) / n
            rm = (r_in + r_out) / 2
            boxes.append(((rm * math.cos(t), rm * math.sin(t), (z0 + z1) / 2),
                          (r_out - r_in, 2 * r_out * math.tan(math.pi / n) + 4, z1 - z0), (0, 0, math.degrees(t))))

    if bottom:
        ring_slab(hole, rh + 25, lo - 60, lo - 30)   # bottom plate (art: holed_plate, lo - 0.6 .. lo - 0.3)
    else:
        ngon_slab(rh + 100, 0, 45)                   # plinth: poly(radius + 1 m)
    steps = 10
    if not bottom:
        f_lo, f_hi = (rh + 35) / rh, 0.55            # roof: the overhang band down to the top, poly(radius * 0.55)
        for i in range(steps):
            z0 = roof_lo + (roof_hi - roof_lo) * i / steps
            z1 = roof_lo + (roof_hi - roof_lo) * (i + 1) / steps
            ngon_slab(rh * (f_lo + (f_hi - f_lo) * (i + 0.5) / steps), z0, z1 + 2)
        ngon_slab(rh * 0.25, roof_hi, roof_hi + 50)  # disk on top (art: cyl radius * 0.25)
        boxes.append(((0, 0, roof_hi + 90), (80, 80, 80), (0, 0, 0)))   # mast and beacon
        vent_z = hi + 150 + 250 * (1 - (0.75 - 0.55) / 0.45) - 40
        vent_top = roof_hi + 60
    else:
        # Roof with the top collar's hole (art: hub_body(top_hole=...)): the light band as a ring (hole to wall), then a
        # low cone ring rising JunctionTopRoofRiseCm from the lip to the hole + 40, as stepped rings; an orange sleeve
        # round the hole from the ceiling up past the cone.
        rise = constant("JunctionTopRoofRiseCm")
        roof_top = hi + 150 + rise
        r_top = hole + 40
        ring_slab(hole, rh, hi, hi + 150)
        for i in range(steps):
            z0 = hi + 150 + rise * i / steps
            z1 = hi + 150 + rise * (i + 1) / steps
            ring_slab(hole, rh + 10 - (rh + 10 - r_top) * (i + 0.5) / steps, z0, z1 + 2)
        ring_slab(hole - 5, hole + 60, hi, roof_top + 30)
        vent_z = hi + 150 + rise * (rh + 10 - 0.75 * rh) / (rh + 10 - r_top) - 40
        vent_top = roof_top + 120
    for a in (60, 240):                              # roof vents (art: hub_body, at 0.75 radius)
        vx, vy = 0.75 * rh * math.cos(math.radians(a)), 0.75 * rh * math.sin(math.radians(a))
        boxes.append(((vx, vy, (vent_z + vent_top) / 2), (90, 90, vent_top - vent_z), (0, 0, 0)))
        boxes.append(((vx, vy, vent_top + 7.5), (124, 124, 15), (0, 0, 0)))

    columns = 96                                     # drum wall
    for j in range(columns):
        t0, t1 = 2 * math.pi * j / columns, 2 * math.pi * (j + 1) / columns
        d = 0.0
        for q_of in (lambda t: abs(math.sin(t)), lambda t: abs(math.cos(t))):   # X collars, Y collars
            q = rh * max(q_of(t0), q_of(t1))         # the column's edge farther from the collar axis: no gap
            if q < r:
                d = max(d, math.sqrt(r * r - q * q))
        tm = (t0 + t1) / 2
        cx, cy = (rh - wt / 2) * math.cos(tm), (rh - wt / 2) * math.sin(tm)
        width = 2 * rh * math.tan(math.pi / columns) + 4
        for z0, z1 in ([(wall_lo, J_Z - d), (J_Z + d, wall_top)] if d > 0 else [(wall_lo, wall_top)]):
            if z1 - z0 > 5:
                boxes.append(((cx, cy, (z0 + z1) / 2), (wt, width, z1 - z0), (0, 0, math.degrees(tm))))

    sides = int(constant("CollisionShellSides"))
    half_chord = r * math.tan(math.pi / sides) + 2
    rc = r - wt / 2
    for k in range(4):
        yaw = 90 * k
        fwd = (math.cos(math.radians(yaw)), math.sin(math.radians(yaw)))
        right = (-fwd[1], fwd[0])
        for s in range(sides):
            ang = 2 * math.pi * s / sides             # 0 = straight up
            lat, up = math.sin(ang), math.cos(ang)
            q = (r + 20) * abs(lat) + half_chord * abs(up)   # widest lateral reach of this facet
            start = math.sqrt(max((rh - wt) ** 2 - q * q, 0.0)) - 10   # from inside the drum wall
            mid = (start + J_PORT) / 2
            cx = fwd[0] * mid + right[0] * lat * rc
            cy = fwd[1] * mid + right[1] * lat * rc
            boxes.append(((cx, cy, J_Z + up * rc), (J_PORT - start, 2 * half_chord, wt), (math.degrees(ang), 0, yaw)))
        # Outer rods along each collar, like the tube's (ACargoTubeBuildable::AddTubeCollision), so players can stand
        # on them; from inside the bulkhead (art: junction_collar) out to the port.
        rod_z = constant("PodTierOffsetCm")
        rod_half = constant("OuterRodRadiusCm")
        rod_y = math.sqrt(constant("OuterRodAxisDistanceCm") ** 2 - rod_z ** 2)
        for side in (-1, 1):
            for tier in (-1, 1):
                start = math.sqrt(max((rh - 15) ** 2 - (rod_y + rod_half) ** 2, 0.0))
                mid = (start + J_PORT) / 2
                cx = fwd[0] * mid + right[0] * side * rod_y
                cy = fwd[1] * mid + right[1] * side * rod_y
                boxes.append(((cx, cy, J_Z + tier * rod_z), (J_PORT - start, 2 * rod_half, 2 * rod_half), (0, 0, yaw)))

    top = constant("JunctionWalkwayTopCm")
    if not bottom:
        ngon_slab(rh - wt / 2, top - 30, top)        # floor over the whole drum, flush with the collars' floor
        return boxes
    ring_slab(hole, rh - wt / 2, top - 30, top)      # floor ring round the hole
    rail = constant("JunctionBottomRailHeightCm")
    ring_slab(hole + 3, hole + 13, top, top + rail, n=32)   # railing round the hole (art: circle(hole + 0.08, 32))
    # The vertical collars: 16 slabs round Z each, plate underside down to port 4 and sleeve top up to port 5.
    for z0, z1 in ((J_Z - J_PORT, lo - 60), (roof_top + 30, J_Z + J_PORT)):
        for s in range(sides):
            t = 2 * math.pi * s / sides
            boxes.append(((rc * math.cos(t), rc * math.sin(t), (z0 + z1) / 2), (wt, 2 * half_chord, z1 - z0), (0, 0, math.degrees(t))))
    return boxes


add_box_collision(junction_mesh, boxes=junction_collision_boxes())
if find(f"{ROOT}/Build_CargoTubeJunction") is not None:
    lib.delete_asset(f"{ROOT}/Build_CargoTubeJunction")
junction_bp = create_blueprint("Build_CargoTubeJunction", unreal.load_class(None, f"/Script/{MOD}.CargoTubeJunction"))
root = sub.k2_gather_subobject_data_for_blueprint(junction_bp)[0]
handle, fail = sub.add_new_subobject(unreal.AddNewSubobjectParams(parent_handle=root, new_class=unreal.StaticMeshComponent,
                                                                 blueprint_context=junction_bp))
if not BFL.is_handle_valid(handle):
    raise RuntimeError(f"adding the junction mesh failed: {fail}")
sub.rename_subobject(handle, unreal.Text("Mesh"))
BFL.get_object_for_blueprint(BFL.get_data(handle), junction_bp).set_editor_property("static_mesh", junction_mesh)
unreal.BlueprintEditorLibrary.compile_blueprint(junction_bp)
# Clearance: the drum as an octagon inside it (four bars at 0/45/90/135 degrees), so the corners between the tubes
# stay free for other buildings.
junction_clearances = []
jap = J_RADIUS * math.cos(math.pi / 8) - 5
jbar, jz = jap * math.tan(math.pi / 8), J_HEIGHT - 5
for yaw in (0, 45, 90, 135):
    c = unreal.FGClearanceData()
    qz, qw = math.sin(math.radians(yaw) / 2), math.cos(math.radians(yaw) / 2)
    c.import_text(f"(Type=CT_Default,ClearanceBox=(Min=(X={-jap},Y={-jbar},Z=0),Max=(X={jap},Y={jbar},Z={jz}),IsValid=True),"
                  f"RelativeTransform=(Rotation=(X=0,Y=0,Z={qz},W={qw}),Translation=(X=0,Y=0,Z=0),Scale3D=(X=1,Y=1,Z=1)))")
    junction_clearances.append(c)
JUNCTION_TEXT = ("A 4-way intersection for cargo tubes. Build tubes from its four ports; pods route through it from any "
                 "port to any other, one pod inside at a time.")
set_props(cdo(junction_bp), {
    "m_display_name": unreal.Text("Cargo Tube Junction"),
    "m_description": unreal.Text(JUNCTION_TEXT),
    "m_clearance_data": junction_clearances,
})
save(junction_bp)

junction_desc = create_blueprint("Desc_CargoTubeJunction", unreal.load_class(None, "/Script/FactoryGame.FGBuildingDescriptor"))
unreal.BlueprintEditorLibrary.compile_blueprint(junction_desc)
set_props(cdo(junction_desc), {
    "m_buildable_class": junction_bp.generated_class(),
    "m_display_name": unreal.Text("Cargo Tube Junction"),
    "m_description": unreal.Text(JUNCTION_TEXT),
    "m_small_icon": mod_icon("IC_CargoTubeJunction", 64),
    "m_persistent_big_icon": mod_icon("IC_CargoTubeJunction", 256),
    "m_category": vanilla_desc.get_editor_property("m_category"),
    "m_sub_categories": SUBCATS,
    "m_menu_priority": 1.5,
})
save(junction_desc)

JUNCTION_COST = [  # DESIGN.md "Costs" (first guess, 2026-11-25)
    ("/Game/FactoryGame/Resource/Parts/ElectromagneticControlRod/Desc_ElectromagneticControlRod.Desc_ElectromagneticControlRod_C", 4),
    ("/Game/FactoryGame/Resource/Parts/SteelPlate/Desc_SteelPlate.Desc_SteelPlate_C", 10),   # Steel Beam
    ("/Game/FactoryGame/Resource/Parts/Cement/Desc_Cement.Desc_Cement_C", 20),               # Concrete
]
junction_recipe = create_blueprint("Recipe_CargoTubeJunction", unreal.load_class(None, "/Script/FactoryGame.FGRecipe"))
unreal.BlueprintEditorLibrary.compile_blueprint(junction_recipe)
set_props(cdo(junction_recipe), {
    "m_ingredients": [amount(unreal.load_class(None, p), n) for p, n in JUNCTION_COST],
    "m_product": [amount(junction_desc.generated_class(), 1)],
    "m_produced_in": vanilla_recipe.get_editor_property("m_produced_in"),
    "m_manufactoring_duration": vanilla_recipe.get_editor_property("m_manufactoring_duration"),
})
save(junction_recipe)
jb = junction_mesh.get_bounding_box()
log(f"junction: mesh {jb.max - jb.min}, holo {cdo(junction_bp).get_editor_property('m_hologram_class')}, recipe "
    + ", ".join(f"{i.get_editor_property('amount')}x {i.get_editor_property('item_class').get_name()}"
                for i in cdo(junction_recipe).get_editor_property('m_ingredients')))

# --- Bottom entry junction (native ACargoTubeJunctionBottom: the junction plus port 4 facing down, made in C++) -------
# Same hologram as the junction (it lifts itself and snaps port 4 onto upward tube ends). No plinth, so the clearance
# starts at the bottom plate; the vertical collar below it is left out, like the side collars.
junction_bottom_mesh = find(f"{ROOT}/Mesh/SM_CargoTube_JunctionBottom") or art_mesh("SM_CargoTube_JunctionBottom", "SM_CargoTube_JunctionBottom")
add_box_collision(junction_bottom_mesh, boxes=junction_collision_boxes(bottom=True))
if find(f"{ROOT}/Build_CargoTubeJunctionBottom") is not None:
    lib.delete_asset(f"{ROOT}/Build_CargoTubeJunctionBottom")
jbottom_bp = create_blueprint("Build_CargoTubeJunctionBottom", unreal.load_class(None, f"/Script/{MOD}.CargoTubeJunctionBottom"))
root = sub.k2_gather_subobject_data_for_blueprint(jbottom_bp)[0]
handle, fail = sub.add_new_subobject(unreal.AddNewSubobjectParams(parent_handle=root, new_class=unreal.StaticMeshComponent,
                                                                 blueprint_context=jbottom_bp))
if not BFL.is_handle_valid(handle):
    raise RuntimeError(f"adding the bottom entry junction mesh failed: {fail}")
sub.rename_subobject(handle, unreal.Text("Mesh"))
BFL.get_object_for_blueprint(BFL.get_data(handle), jbottom_bp).set_editor_property("static_mesh", junction_bottom_mesh)
unreal.BlueprintEditorLibrary.compile_blueprint(jbottom_bp)
jbottom_clearances = []
jz0 = J_Z - DIAMETER / 2 - 80 - 60 + 5               # bottom plate (art: lo - 0.6)
for yaw in (0, 45, 90, 135):
    c = unreal.FGClearanceData()
    qz, qw = math.sin(math.radians(yaw) / 2), math.cos(math.radians(yaw) / 2)
    c.import_text(f"(Type=CT_Default,ClearanceBox=(Min=(X={-jap},Y={-jbar},Z={jz0}),Max=(X={jap},Y={jbar},Z={jz}),IsValid=True),"
                  f"RelativeTransform=(Rotation=(X=0,Y=0,Z={qz},W={qw}),Translation=(X=0,Y=0,Z=0),Scale3D=(X=1,Y=1,Z=1)))")
    jbottom_clearances.append(c)
JUNCTION_BOTTOM_NAME = "Cargo Tube Bottom Entry Junction"
JUNCTION_BOTTOM_TEXT = ("A cargo tube junction with two more ports, one facing straight down and one straight up, for vertical "
                        "tubes. Aim it at the top end of a tube to sit on it, at the bottom end to hang from it, or at a "
                        "vertical tube to cut into it. Pods route through it from any port to any other.")
set_props(cdo(jbottom_bp), {
    "m_display_name": unreal.Text(JUNCTION_BOTTOM_NAME),
    "m_description": unreal.Text(JUNCTION_BOTTOM_TEXT),
    "m_clearance_data": jbottom_clearances,
})
save(jbottom_bp)

jbottom_desc = create_blueprint("Desc_CargoTubeJunctionBottom", unreal.load_class(None, "/Script/FactoryGame.FGBuildingDescriptor"))
unreal.BlueprintEditorLibrary.compile_blueprint(jbottom_desc)
set_props(cdo(jbottom_desc), {
    "m_buildable_class": jbottom_bp.generated_class(),
    "m_display_name": unreal.Text(JUNCTION_BOTTOM_NAME),
    "m_description": unreal.Text(JUNCTION_BOTTOM_TEXT),
    "m_small_icon": mod_icon("IC_CargoTubeJunctionBottom", 64),
    "m_persistent_big_icon": mod_icon("IC_CargoTubeJunctionBottom", 256),
    "m_category": vanilla_desc.get_editor_property("m_category"),
    "m_sub_categories": SUBCATS,
    "m_menu_priority": 1.6,
})
save(jbottom_desc)

JUNCTION_BOTTOM_COST = [  # DESIGN.md "Costs" (first guess, 2026-11-26): one more port, no concrete plinth
    ("/Game/FactoryGame/Resource/Parts/ElectromagneticControlRod/Desc_ElectromagneticControlRod.Desc_ElectromagneticControlRod_C", 5),
    ("/Game/FactoryGame/Resource/Parts/SteelPlate/Desc_SteelPlate.Desc_SteelPlate_C", 14),   # Steel Beam
    ("/Game/FactoryGame/Resource/Parts/Cement/Desc_Cement.Desc_Cement_C", 8),                # Concrete
]
jbottom_recipe = create_blueprint("Recipe_CargoTubeJunctionBottom", unreal.load_class(None, "/Script/FactoryGame.FGRecipe"))
unreal.BlueprintEditorLibrary.compile_blueprint(jbottom_recipe)
set_props(cdo(jbottom_recipe), {
    "m_ingredients": [amount(unreal.load_class(None, p), n) for p, n in JUNCTION_BOTTOM_COST],
    "m_product": [amount(jbottom_desc.generated_class(), 1)],
    "m_produced_in": vanilla_recipe.get_editor_property("m_produced_in"),
    "m_manufactoring_duration": vanilla_recipe.get_editor_property("m_manufactoring_duration"),
})
save(jbottom_recipe)
jbb = junction_bottom_mesh.get_bounding_box()
log(f"bottom entry junction: mesh {jbb.max - jbb.min}, class {cdo(jbottom_bp).get_class().get_name()}, recipe "
    + ", ".join(f"{i.get_editor_property('amount')}x {i.get_editor_property('item_class').get_name()}"
                for i in cdo(jbottom_recipe).get_editor_property('m_ingredients')))

# --- Report what actually got saved --------------------------------------------------------------
h, b, d, r = cdo(holo_bp), cdo(build_bp), cdo(desc_bp), cdo(recipe_bp)
log("holo: " + ", ".join(f"{p}={h.get_editor_property(p)}" for p in
                         ["m_bend_radius", "m_bend_radius2d", "m_min_bend_radius", "m_max_spline_length"]))
log("holo modes: " + ", ".join(str(h.get_editor_property(p)) for p in copy))
log(f"build: mesh={b.get_editor_property('m_mesh')} length={b.get_editor_property('m_mesh_length')} "
    f"holo={b.get_editor_property('m_hologram_class')}")
log(f"subcategory: {cdo(subcat_bp).get_editor_property('m_display_name')} priority={cdo(subcat_bp).get_editor_property('m_menu_priority')}")
log(f"desc: subcats={d.get_editor_property('m_sub_categories')} priority={d.get_editor_property('m_menu_priority')}")
log("recipe: " + ", ".join(f"{i.get_editor_property('amount')}x {i.get_editor_property('item_class').get_name()}"
                           for i in r.get_editor_property('m_ingredients'))
    + f" producedIn={r.get_editor_property('m_produced_in')}")
# --- Fluid variants (2026-11-25): Fluid Tube Station, its module and the fluid pod ------------------------------
# Native ACargoTubeFluidStation / ACargoTubeFluidStationModule make their pipe ports (Pipe0 / PipeIn1) in C++, at the
# art's SOCKET_Pipe0 / SOCKET_PipeIn1; the Blueprints only add the meshes. No belt port components on either.
PLASTIC = "/Game/FactoryGame/Resource/Parts/Plastic/Desc_Plastic.Desc_Plastic_C"
for src in ("SM_CargoTube_FluidStationBase", "SM_CargoTube_FluidStationModule", "SM_CargoTube_FluidPod"):
    if src not in MANIFEST:
        raise RuntimeError(f"{src} is not in manifest.json (run the art build)")
fluid_station_mesh = art_mesh("SM_CargoTube_FluidStationBase", "SM_CargoTube_FluidStationBase")
add_box_collision(fluid_station_mesh, center=(0, 0, STATION_FOOTPRINT[2] / 2), size=STATION_FOOTPRINT)
fluid_module_mesh = art_mesh("SM_CargoTube_FluidStationModule", "SM_CargoTube_FluidStationModule")
add_box_collision(fluid_module_mesh, center=(0, 0, MODULE_FOOTPRINT[2] / 2), size=MODULE_FOOTPRINT)
fluid_pod_mesh = art_mesh("SM_CargoTube_FluidPod", "SM_CargoTube_FluidPod")   # no collision, like the cargo pod

fluid_pod_bp = create_blueprint("BP_CargoFluidPod", unreal.load_class(None, f"/Script/{MOD}.CargoPod"))
unreal.BlueprintEditorLibrary.compile_blueprint(fluid_pod_bp)
set_props(cdo(fluid_pod_bp), {"m_pod_mesh": fluid_pod_mesh})
save(fluid_pod_bp)


def add_mesh_components(bp, meshes):
    """Adds one StaticMeshComponent per (name, mesh, movable) under the Blueprint's root."""
    r = sub.k2_gather_subobject_data_for_blueprint(bp)[0]
    for name, mesh, movable in meshes:
        h_, fail = sub.add_new_subobject(unreal.AddNewSubobjectParams(parent_handle=r, new_class=unreal.StaticMeshComponent,
                                                                      blueprint_context=bp))
        if not BFL.is_handle_valid(h_):
            raise RuntimeError(f"adding {name} to {bp.get_name()} failed: {fail}")
        sub.rename_subobject(h_, unreal.Text(name))
        comp = BFL.get_object_for_blueprint(BFL.get_data(h_), bp)
        comp.set_editor_property("static_mesh", mesh)
        if movable:
            comp.set_editor_property("mobility", unreal.ComponentMobility.MOVABLE)
    unreal.BlueprintEditorLibrary.compile_blueprint(bp)


def make_buildable(name, native, display, text, meshes, clearance_data, extra=None):
    if find(f"{ROOT}/{name}") is not None:
        lib.delete_asset(f"{ROOT}/{name}")
    bp = create_blueprint(name, unreal.load_class(None, f"/Script/{MOD}.{native}"))
    add_mesh_components(bp, meshes)
    props = {"m_display_name": unreal.Text(display), "m_description": unreal.Text(text), "m_clearance_data": [clearance_data]}
    props.update(extra or {})
    set_props(cdo(bp), props)
    save(bp)
    return bp


def make_desc_and_recipe(base, bp, display, text, icon_base, priority, cost):
    desc = create_blueprint(f"Desc_{base}", unreal.load_class(None, "/Script/FactoryGame.FGBuildingDescriptor"))
    unreal.BlueprintEditorLibrary.compile_blueprint(desc)
    set_props(cdo(desc), {
        "m_buildable_class": bp.generated_class(),
        "m_display_name": unreal.Text(display),
        "m_description": unreal.Text(text),
        "m_small_icon": mod_icon(icon_base, 64),
        "m_persistent_big_icon": mod_icon(icon_base, 256),
        "m_category": vanilla_desc.get_editor_property("m_category"),
        "m_sub_categories": SUBCATS,
        "m_menu_priority": priority,
    })
    save(desc)
    recipe = create_blueprint(f"Recipe_{base}", unreal.load_class(None, "/Script/FactoryGame.FGRecipe"))
    unreal.BlueprintEditorLibrary.compile_blueprint(recipe)
    set_props(cdo(recipe), {
        "m_ingredients": [amount(unreal.load_class(None, p), n) for p, n in cost],
        "m_product": [amount(desc.generated_class(), 1)],
        "m_produced_in": vanilla_recipe.get_editor_property("m_produced_in"),
        "m_manufactoring_duration": vanilla_recipe.get_editor_property("m_manufactoring_duration"),
    })
    save(recipe)
    log(f"{base}: recipe " + ", ".join(f"{i.get_editor_property('amount')}x {i.get_editor_property('item_class').get_name()}"
                                       for i in cdo(recipe).get_editor_property('m_ingredients')))
    return desc, recipe


FLUID_STATION_TEXT = ("Snaps to the side of a cargo tube, or stands on its own on legs, like the Cargo Tube Station, but for liquids and gases. One pipe port: "
                      "it pulls fluid in while in Supply mode and pumps it out in Request mode.\n"
                      "Supply: offers whatever fluid it holds. Request: its fluid pod fetches the chosen fluid from the nearest "
                      "Fluid Tube Station in Supply mode that has it.\nPress E to configure.")
fluid_station_bp = make_buildable(
    "Build_CargoTubeFluidStation", "CargoTubeFluidStation", "Fluid Tube Station", FLUID_STATION_TEXT,
    [("Mesh", fluid_station_mesh, False), ("Clamp", station_clamp_mesh, True)],   # the clamp is pitched at runtime
    clearance, {"m_pod_class": fluid_pod_bp.generated_class()})
make_desc_and_recipe("CargoTubeFluidStation", fluid_station_bp, "Fluid Tube Station", FLUID_STATION_TEXT,
                     "IC_CargoTubeFluidStation", 2.2, [  # DESIGN.md "Costs": the station's, with Plastic for the Rubber
    ("/Game/FactoryGame/Resource/Parts/Motor/Desc_Motor.Desc_Motor_C", 2),
    (EM_CONTROL_ROD, 5),
    (PLASTIC, 10),
    ("/Game/FactoryGame/Resource/Parts/ModularFrame/Desc_ModularFrame.Desc_ModularFrame_C", 10),
])

FLUID_MODULE_TEXT = ("Stacks on a Fluid Tube Station, or on another fluid module. No limit.\n"
                     "Each module adds storage, a pipe port of its own, and one more fluid pod for Request mode.")
fluid_module_bp = make_buildable(
    "Build_CargoTubeFluidStationModule", "CargoTubeFluidStationModule", "Fluid Tube Station Module", FLUID_MODULE_TEXT,
    [("Mesh", fluid_module_mesh, False)], module_clearance)
make_desc_and_recipe("CargoTubeFluidStationModule", fluid_module_bp, "Fluid Tube Station Module", FLUID_MODULE_TEXT,
                     "IC_CargoTubeFluidStationModule", 2.7, [  # half a fluid station, without its motors
    (EM_CONTROL_ROD, 2),
    (PLASTIC, 5),
    ("/Game/FactoryGame/Resource/Parts/ModularFrame/Desc_ModularFrame.Desc_ModularFrame_C", 5),
])
fs = cdo(fluid_station_bp)
log(f"fluid station: pod={fs.get_editor_property('m_pod_class')}, holo={fs.get_editor_property('m_hologram_class')}; "
    f"fluid module holo={cdo(fluid_module_bp).get_editor_property('m_hologram_class')}")

log("done")
