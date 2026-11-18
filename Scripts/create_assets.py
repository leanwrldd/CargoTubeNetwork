# Creates CargoTubeNetwork's editor assets. Re-runnable: existing assets are reused and their
# properties re-applied. Run through the Python commandlet (Scripts/create_assets.ps1), after
# the editor target is built and Art/build_tube_mesh.py has written Art/Export/*.fbx.
# The very first run logs Plugin_Missing_GameFeatureData and may exit 1 (the plugin registers
# before this script runs); a second run confirms "transitioned successfully ... Active".
import os
import re

import unreal

MOD = "CargoTubeNetwork"
ROOT = f"/{MOD}"
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXPORT = os.path.join(REPO, "Art", "Export")
CONSTANTS = os.path.join(REPO, "Source", MOD, "Public", "CargoTubeConstants.h")

DISPLAY_NAME = "Cargo Tube"
DESCRIPTION = ("Greybox prototype of the CargoTube Network tube: a 6 m dual-lane tube for cargo pods.\n"
               "Connects only to other cargo tubes. Carries nothing yet.")

VANILLA_HOLO = "/Game/FactoryGame/Buildable/Factory/-Shared/Holo_PipeHyper.Holo_PipeHyper_C"
VANILLA_DESC = "/Game/FactoryGame/Buildable/Factory/PipeHyper/Desc_PipeHyper.Desc_PipeHyper_C"
VANILLA_RECIPE = "/Game/FactoryGame/Recipes/Buildings/Recipe_PipeHyper.Recipe_PipeHyper_C"
VANILLA_ICON = "/Game/FactoryGame/Buildable/Factory/PipeHyper/UI/HyperTube_256.HyperTube_256"
COST_MULTIPLIER = 4   # placeholder: four hypertubes' worth of parts per piece

lib = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()
mel = unreal.MaterialEditingLibrary


def log(msg):
    unreal.log(f"CTN: {msg}")


def constant(name):
    m = re.search(rf"\b{name}\s*=\s*([0-9.]+)f?;", open(CONSTANTS, encoding="utf-8").read())
    return float(m.group(1))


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


def import_mesh(name, scale=1.0):
    task = unreal.AssetImportTask()
    task.set_editor_property("filename", os.path.join(EXPORT, f"{name}.fbx"))
    task.set_editor_property("destination_path", f"{ROOT}/Mesh")
    task.set_editor_property("destination_name", name)
    task.set_editor_property("automated", True)
    task.set_editor_property("replace_existing", True)
    task.set_editor_property("save", True)
    task.set_editor_property("options", fbx_options(scale))
    tools.import_asset_tasks([task])
    return find(f"{ROOT}/Mesh/{name}")


mesh = import_mesh("SM_CargoTube_Segment")
ext = mesh.get_bounding_box().max - mesh.get_bounding_box().min
# Blender's FBX unit handling can land the mesh 100x off either way (cm modelled as metres, or
# metres read as cm). Fix the scale from the measured diameter rather than guessing the cause.
ratio = DIAMETER / max(ext.y, 1e-3)
if abs(ratio - 1.0) > 0.01:
    scale = 10 ** round(__import__("math").log10(ratio))
    log(f"mesh imported at {ext}; reimporting at uniform scale {scale}")
    mesh = import_mesh("SM_CargoTube_Segment", scale)
    ext = mesh.get_bounding_box().max - mesh.get_bounding_box().min
log(f"mesh bounds size=({ext.x:.1f}, {ext.y:.1f}, {ext.z:.1f}) expected=({SEGMENT:.0f}, {DIAMETER:.0f}, {DIAMETER:.0f})")
if abs(ext.x - SEGMENT) > 1.0 or abs(ext.y - DIAMETER) > 2.0 or abs(ext.z - DIAMETER) > 2.0:
    unreal.log_error("CTN: mesh bounds do not match CargoTubeConstants.h (axis or scale problem)")


# --- Material: plain grey, usable on spline meshes and instanced meshes (pipes use both) -----
mat_path = f"{ROOT}/Materials/M_CargoTube_Greybox"
mat = find(mat_path)
if mat is None:
    mat = tools.create_asset("M_CargoTube_Greybox", f"{ROOT}/Materials", unreal.Material, unreal.MaterialFactoryNew())
else:
    mel.delete_all_material_expressions(mat)
col = mel.create_material_expression(mat, unreal.MaterialExpressionConstant3Vector, -400, 0)
col.set_editor_property("constant", unreal.LinearColor(0.32, 0.34, 0.37, 1.0))
mel.connect_material_property(col, "", unreal.MaterialProperty.MP_BASE_COLOR)
for value, prop, y in ((0.5, unreal.MaterialProperty.MP_METALLIC, 150), (0.45, unreal.MaterialProperty.MP_ROUGHNESS, 300)):
    k = mel.create_material_expression(mat, unreal.MaterialExpressionConstant, -400, y)
    k.set_editor_property("r", value)
    mel.connect_material_property(k, "", prop)
set_props(mat, {"used_with_spline_meshes": True, "used_with_instanced_static_meshes": True, "two_sided": True})
mel.recompile_material(mat)
save(mat)
mesh.set_material(0, mat)
save(mesh)

# --- Hologram: native ACargoTubeHologram, with the hypertube's build modes and supports -------
vanilla_holo = unreal.get_default_object(unreal.load_class(None, VANILLA_HOLO))
holo_bp = create_blueprint("Holo_CargoTube", unreal.load_class(None, f"/Script/{MOD}.CargoTubeHologram"))
unreal.BlueprintEditorLibrary.compile_blueprint(holo_bp)
copy = ["m_default_pipeline_support_recipe", "m_default_pipeline_wall_support_recipe",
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

# --- Descriptor: in the build menu next to the Hypertube ---------------------------------------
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
    "m_sub_categories": vanilla_desc.get_editor_property("m_sub_categories"),
    "m_menu_priority": vanilla_desc.get_editor_property("m_menu_priority") + 0.5,
})
save(desc_bp)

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
    "m_ingredients": [amount(i.get_editor_property("item_class"), i.get_editor_property("amount") * COST_MULTIPLIER)
                      for i in vanilla_recipe.get_editor_property("m_ingredients")],
    "m_product": [amount(desc_bp.generated_class(), 1)],
    "m_produced_in": vanilla_recipe.get_editor_property("m_produced_in"),
    "m_manufactoring_duration": vanilla_recipe.get_editor_property("m_manufactoring_duration"),
})
save(recipe_bp)

# --- Report what actually got saved --------------------------------------------------------------
h, b, d, r = cdo(holo_bp), cdo(build_bp), cdo(desc_bp), cdo(recipe_bp)
log("holo: " + ", ".join(f"{p}={h.get_editor_property(p)}" for p in
                         ["m_bend_radius", "m_bend_radius2d", "m_min_bend_radius", "m_max_spline_length"]))
log("holo modes: " + ", ".join(str(h.get_editor_property(p)) for p in copy))
log(f"build: mesh={b.get_editor_property('m_mesh')} length={b.get_editor_property('m_mesh_length')} "
    f"holo={b.get_editor_property('m_hologram_class')}")
log(f"desc: subcats={d.get_editor_property('m_sub_categories')} priority={d.get_editor_property('m_menu_priority')}")
log("recipe: " + ", ".join(f"{i.get_editor_property('amount')}x {i.get_editor_property('item_class').get_name()}"
                           for i in r.get_editor_property('m_ingredients'))
    + f" producedIn={r.get_editor_property('m_produced_in')}")
log("done")
