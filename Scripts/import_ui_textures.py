# Imports the station window art (Art/UI/Export/*.png, made by Art/UI/build_ui_art.py) as UI textures
# into /CargoTubeNetwork/UI/. Re-runnable: re-imports over existing assets and re-applies settings.
# Run through the Python commandlet: Scripts/import_ui_textures.ps1
import os

import unreal

MOD = "CargoTubeNetwork"
DEST = f"/{MOD}/UI"
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(REPO, "Art", "UI", "Export")
NAMES = ["T_CTS_Backdrop", "T_CTS_Card", "T_CTS_Panel", "T_CTS_SlotRecess", "T_CTS_Divider"]


def log(msg):
    unreal.log(f"CTN: {msg}")


tasks = []
for name in NAMES:
    t = unreal.AssetImportTask()
    t.filename = os.path.join(SRC, name + ".png")
    t.destination_path = DEST
    t.destination_name = name
    t.automated = True
    t.replace_existing = True
    t.save = False
    tasks.append(t)
unreal.AssetToolsHelpers.get_asset_tools().import_asset_tasks(tasks)

for name in NAMES:
    path = f"{DEST}/{name}"
    tex = unreal.EditorAssetLibrary.load_asset(path)
    if not isinstance(tex, unreal.Texture2D):
        unreal.log_error(f"CTN: import failed for {path}")
        continue
    tex.set_editor_property("lod_group", unreal.TextureGroup.TEXTUREGROUP_UI)
    tex.set_editor_property("compression_settings", unreal.TextureCompressionSettings.TC_EDITOR_ICON)  # UserInterface2D (RGBA)
    tex.set_editor_property("mip_gen_settings", unreal.TextureMipGenSettings.TMGS_NO_MIPMAPS)
    tex.set_editor_property("srgb", True)
    tex.set_editor_property("never_stream", True)
    unreal.EditorAssetLibrary.save_loaded_asset(tex, only_if_is_dirty=False)
    log(f"imported {path} {tex.blueprint_get_size_x()}x{tex.blueprint_get_size_y()} "
        f"group={tex.get_editor_property('lod_group')} comp={tex.get_editor_property('compression_settings')} "
        f"mips={tex.get_editor_property('mip_gen_settings')} srgb={tex.get_editor_property('srgb')} "
        f"neverstream={tex.get_editor_property('never_stream')}")
