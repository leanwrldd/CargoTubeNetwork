# Imports the build menu icons (Art/Icons/Export/IC_*_256.png and _64.png, rendered by
# Art/Models/build_cargotube_models.py -- --icons) into /CargoTubeNetwork/Icons/ and sets them as the
# descriptors' big and small icons (IC_CargoPod has no descriptor; the research nodes use it). Re-runnable. Run through the Python commandlet: Scripts/import_icons.ps1
import os

import unreal

MOD = "CargoTubeNetwork"
ROOT = f"/{MOD}"
DEST = f"{ROOT}/Icons"
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(REPO, "Art", "Icons", "Export")
# descriptor -> icon base name
ICONS = {
    "Desc_CargoTube": "IC_CargoTube",
    "Desc_CargoTubeSupport": "IC_CargoTubeSupport",
    "Desc_CargoTubeStation": "IC_CargoTubeStation",
    "Desc_CargoTubeStationModule": "IC_CargoTubeStationModule",
    "Desc_CargoTubeFluidStation": "IC_CargoTubeFluidStation",
    "Desc_CargoTubeFluidStationModule": "IC_CargoTubeFluidStationModule",
    "Desc_CargoTubeJunction": "IC_CargoTubeJunction",
    "Desc_CargoTubeJunctionBottom": "IC_CargoTubeJunctionBottom",
}
lib = unreal.EditorAssetLibrary


def log(msg):
    unreal.log(f"CTN: {msg}")


EXTRA = ["IC_CargoPod"]   # no descriptor; used by the research nodes (Scripts/create_research.py)
names = [f"{base}_{size}" for base in list(ICONS.values()) + EXTRA for size in (256, 64)]
tasks = []
for name in names:
    t = unreal.AssetImportTask()
    t.filename = os.path.join(SRC, name + ".png")
    t.destination_path = DEST
    t.destination_name = name
    t.automated = True
    t.replace_existing = True
    t.save = False
    tasks.append(t)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)

tex = {}
for name in names:
    path = f"{DEST}/{name}"
    t = lib.load_asset(path)
    if not isinstance(t, unreal.Texture2D):
        unreal.log_error(f"CTN: import failed for {path}")
        continue
    t.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
    t.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_EDITOR_ICON)
    t.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    t.set_editor_property("srgb", True)
    t.set_editor_property("never_stream", True)
    lib.save_loaded_asset(t, only_if_is_dirty=False)
    tex[name] = t
    log(f"imported {path} {t.blueprint_get_size_x()}x{t.blueprint_get_size_y()}")

for desc, base in ICONS.items():
    path = f"{ROOT}/{desc}"   # load_asset alone misses unscanned plugin content (as create_assets.find)
    bp = (lib.load_asset(path) if lib.does_asset_exist(path) else None) or unreal.load_object(None, f"{path}.{desc}")
    if bp is None:
        unreal.log_error(f"CTN: {desc} not found")
        continue
    big, small = tex.get(f"{base}_256"), tex.get(f"{base}_64")
    if big is None or small is None:
        unreal.log_error(f"CTN: {desc}: icon textures missing")
        continue
    d = unreal.get_default_object(bp.generated_class())
    d.set_editor_property("m_persistent_big_icon", big)
    d.set_editor_property("m_small_icon", small)
    unreal.BlueprintEditorLibrary.compile_blueprint(bp)
    lib.save_loaded_asset(bp, only_if_is_dirty=False)
    d = unreal.get_default_object(bp.generated_class())
    log(f"{desc}: big={d.get_editor_property('m_persistent_big_icon').get_name()} "
        f"small={d.get_editor_property('m_small_icon').get_name()}")
