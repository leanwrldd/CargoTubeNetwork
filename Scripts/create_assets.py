# Creates CargoTubeNetwork's editor assets. Re-runnable: existing assets are left alone.
# Run through the Python commandlet (see Scripts/create_assets.ps1). The first ever run logs
# Plugin_Missing_GameFeatureData and may exit 1, because the plugin registers before this script
# runs; run it a second time to confirm "transitioned successfully ... Active".
import unreal

MOD = "CargoTubeNetwork"
ROOT = f"/{MOD}"

tools = unreal.AssetToolsHelpers.get_asset_tools()
lib = unreal.EditorAssetLibrary


def log(msg):
    unreal.log(f"CTN: {msg}")


unreal.AssetRegistryHelpers.get_asset_registry().scan_paths_synchronous([ROOT], True)

# --- Game feature data: must be named exactly like the plugin, in the content root -----------
gfd_path = f"{ROOT}/{MOD}"
if lib.does_asset_exist(gfd_path):
    log(f"game feature data already exists: {gfd_path}")
else:
    gfd_cls = unreal.load_class(None, "/Script/FactoryGame.FGGameFeatureData")
    f = unreal.DataAssetFactory()
    f.set_editor_property("data_asset_class", gfd_cls)
    asset = tools.create_asset(MOD, ROOT, gfd_cls, f)
    lib.save_loaded_asset(asset)
    log(f"saved game feature data: {gfd_path}")
