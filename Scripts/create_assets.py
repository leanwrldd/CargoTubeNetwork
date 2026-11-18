# Creates CargoTubeNetwork's editor assets. Re-runnable: existing assets are reused and their
# properties re-applied. Run through the Python commandlet (Scripts/create_assets.ps1), after
# the editor target is built and Art/build_tube_mesh.py has written Art/Export/*.fbx.
# The very first run logs Plugin_Missing_GameFeatureData and may exit 1 (the plugin registers
# before this script runs); a second run confirms "transitioned successfully ... Active".
import json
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


def add_box_collision(m, center=None, size=None):
    """Simple box collision, from the mesh bounds unless center/size (cm) are given. Without any
    collision nothing can hit or even detect the building (other holograms' clearance checks, the
    player), and pipe spline collision is built from the segment mesh's simple collision."""
    ok = -1
    if center is None:
        try:
            unreal.EditorStaticMeshLibrary.remove_collisions(m)
            ok = unreal.EditorStaticMeshLibrary.add_simple_collisions(m, unreal.ScriptingCollisionShapeType.BOX)
        except Exception as e:
            unreal.log_warning(f"CTN: EditorStaticMeshLibrary collision failed on {m.get_name()}: {e}")
    if ok < 0:   # explicit box, or the editor helper is unavailable in the commandlet: write the element directly
        b = m.get_bounding_box()
        box = unreal.KBoxElem()
        box.set_editor_property("center", unreal.Vector(*center) if center is not None else (b.min + b.max) * 0.5)
        size = unreal.Vector(*size) if size is not None else b.max - b.min
        box.set_editor_property("x", size.x)
        box.set_editor_property("y", size.y)
        box.set_editor_property("z", size.z)
        setup = m.get_editor_property("body_setup")
        geom = setup.get_editor_property("agg_geom")
        geom.set_editor_property("box_elems", [box])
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
}


def make_material(name, rgb, metallic, roughness, glass=False, emissive=False):
    path = f"{ROOT}/Materials/{name}"
    m = find(path)
    if m is None:
        m = tools.create_asset(name, f"{ROOT}/Materials", unreal.Material, unreal.MaterialFactoryNew())
    else:
        mel.delete_all_material_expressions(m)
    col = mel.create_material_expression(m, unreal.MaterialExpressionConstant3Vector, -400, 0)
    col.set_editor_property("constant", unreal.LinearColor(*rgb, 1.0))
    mel.connect_material_property(col, "", unreal.MaterialProperty.MP_BASE_COLOR)
    if emissive:
        glow = mel.create_material_expression(m, unreal.MaterialExpressionMultiply, -200, 100)
        glow.set_editor_property("const_b", 4.0)
        mel.connect_material_expressions(col, "", glow, "A")
        mel.connect_material_property(glow, "", unreal.MaterialProperty.MP_EMISSIVE_COLOR)
    for value, prop, y in ((metallic, unreal.MaterialProperty.MP_METALLIC, 200), (roughness, unreal.MaterialProperty.MP_ROUGHNESS, 350)):
        k = mel.create_material_expression(m, unreal.MaterialExpressionConstant, -400, y)
        k.set_editor_property("r", value)
        mel.connect_material_property(k, "", prop)
    props = {"used_with_spline_meshes": True, "used_with_instanced_static_meshes": True, "two_sided": glass}
    if glass:
        props["blend_mode"] = unreal.BlendMode.BLEND_TRANSLUCENT
        a = mel.create_material_expression(m, unreal.MaterialExpressionConstant, -400, 500)
        a.set_editor_property("r", 0.25)
        mel.connect_material_property(a, "", unreal.MaterialProperty.MP_OPACITY)
    set_props(m, props)
    mel.recompile_material(m)
    save(m)
    return m


mat = make_material("M_CargoTube_Greybox", (0.32, 0.34, 0.37), 0.5, 0.45)
SLOT_MATS = {slot: make_material(f"M_{slot}", *look, glass=slot == "CT_Glass", emissive=slot == "CT_Emissive")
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
    return m


# --- Tube segment (art): 1 m along +X, tiled along the spline --------------------------------
mesh = art_mesh("SM_CargoTube_Segment", "SM_CargoTube_Segment")
ext = mesh.get_bounding_box().max - mesh.get_bounding_box().min
if abs(ext.x - SEGMENT) > 1.0 or abs(ext.y - DIAMETER) > 10.0:
    unreal.log_error(f"CTN: tube segment {ext} does not match CargoTubeConstants.h ({SEGMENT} long, {DIAMETER} across)")
# Solid box per segment for spline collision and clearance detection (the tube is a closed shell).
add_box_collision(mesh, center=(SEGMENT / 2, 0, 0), size=(SEGMENT, DIAMETER, DIAMETER))

# Not wired yet (no buildables): imported so they are ready.
for src in ("SM_CargoTube_StationModule", "SM_CargoTube_Junction", "SM_CargoTube_Turnaround"):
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
    # Collision: the pole column up to the tube's underside (the cradle round the tube stays visual).
    pole_top = hgt - constant("OuterDiameterCm") / 2
    add_box_collision(col, center=(0, 0, pole_top / 2), size=(support_w, support_w, pole_top))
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
desc_bp = create_blueprint("Desc_CargoTube", unreal.load_class(None, "/Script/FactoryGame.FGBuildingDescriptor"))
unreal.BlueprintEditorLibrary.compile_blueprint(desc_bp)
set_props(cdo(desc_bp), {
    "m_buildable_class": build_bp.generated_class(),
    "m_display_name": unreal.Text(DISPLAY_NAME),
    "m_description": unreal.Text(DESCRIPTION),
    "m_small_icon": icon,
    "m_persistent_big_icon": icon,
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
    "m_small_icon": icon,
    "m_persistent_big_icon": icon,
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
conn_cls = unreal.load_class(None, "/Script/FactoryGame.FGFactoryConnectionComponent")
half_depth = STATION_FOOTPRINT[1] / 2
add_component("Input0", conn_cls, (-200.0, half_depth, 100.0), 90.0) \
    .set_editor_property("m_direction", unreal.FactoryConnectionDirection.FCD_INPUT)
add_component("Output0", conn_cls, (200.0, half_depth, 100.0), 90.0) \
    .set_editor_property("m_direction", unreal.FactoryConnectionDirection.FCD_OUTPUT)
unreal.BlueprintEditorLibrary.compile_blueprint(station_bp)

clearance = unreal.FGClearanceData()
hx, hy, hz = STATION_FOOTPRINT[0] / 2 - 5, STATION_FOOTPRINT[1] / 2 - 5, STATION_FOOTPRINT[2] - 5
clearance.import_text(f"(Type=CT_Default,ClearanceBox=(Min=(X={-hx},Y={-hy},Z=0),Max=(X={hx},Y={hy},Z={hz}),IsValid=True))")
set_props(cdo(station_bp), {
    "m_display_name": unreal.Text("Cargo Tube Station"),
    "m_description": unreal.Text("Greybox prototype. Snaps to the side of a cargo tube.\n"
                                 "Supply: fills from its conveyor input. Request: a pod fetches the item from the nearest Supply "
                                 "station and the conveyor output drains it.\nConfigure with /ct in chat while standing next to it."),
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
    "m_small_icon": icon,
    "m_persistent_big_icon": icon,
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

s = cdo(station_bp)
log(f"station: pod={s.get_editor_property('m_pod_class')}")
for h_ in sub.k2_gather_subobject_data_for_blueprint(station_bp):
    o = BFL.get_object_for_blueprint(BFL.get_data(h_), station_bp)
    if isinstance(o, unreal.SceneComponent):
        extra = f" dir={o.get_editor_property('m_direction')}" if o.get_class() == conn_cls else ""
        log(f"station component {o.get_name()} ({o.get_class().get_name()}) at {o.get_editor_property('relative_location')}{extra}")
log("station recipe: " + ", ".join(f"{i.get_editor_property('amount')}x {i.get_editor_property('item_class').get_name()}"
                                   for i in cdo(station_recipe).get_editor_property('m_ingredients')))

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
log("done")
