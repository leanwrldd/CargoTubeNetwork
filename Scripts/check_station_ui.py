# Checks the vanilla UI contract of the Cargo Tube Station window against the SML project.
#
# The station window (Source/CargoTubeNetwork/Private/CargoTubeStationWidget.cpp) is native C++ and creates
# NO assets: it builds its widget tree at runtime from the game's own widget Blueprints, loaded by path,
# and drives them through reflection (variable, function, dispatcher and inner widget names). Nothing
# checks those names at compile time, so this script does, against the SML project's copies of the
# vanilla widgets (same names and widget trees as the shipped game, graphs stripped).
#
# Run it after a game or SML update (Scripts/check_station_ui.ps1). Every line prints OK or MISSING;
# a MISSING entry means that part of the window falls back to plain UMG, or a call is skipped and
# logged as "Station UI: ... has no ..." in the game log.
import os
import re

import unreal

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
WIDGET_CPP = os.path.join(REPO, "Source", "CargoTubeNetwork", "Private", "CargoTubeStationWidget.cpp")
CONTENT = r"C:\SF\SML\Content"

# class key (name in CargoTubeVanillaUI) -> members the C++ uses.
# kind: var / fn / dispatcher = must be in the asset's name table; widget:<Class> = a named widget in its tree.
CONTRACT = {
    "Window": [("SetTitle", "fn"), ("OnClose", "dispatcher"), ("mCanShowInventory", "var"), ("SetInventoryVisibility", "fn"),
               ("mCachedPlayerInventoryAddon", "var"),
               ("mCreateInventoryAddonOnConstruction", "var"), ("mTabs", "var"), ("WindowBody", "widget:NamedSlot")],
    "ContentBackground": [],
    "AltBackground": [],
    "Label": [("SetLabelText", "fn"), ("mLabelText", "var")],
    "DarkButton": [("mText", "var"), ("SetText", "fn"), ("SetIsSelected", "fn"), ("mButton", "widget:Button")],
    "StandardButton": [("mText", "var"), ("SetText", "fn"), ("mIconBrush", "var"), ("mHideIcon", "var"), ("mButton", "widget:Button")],
    "InputBox": [("mInputBox", "widget:EditableText"), ("mSearchbarIconSizebox", "widget:SizeBox"), ("mClearSearchButton", "widget:Button"),
                 ("mSearchGamepadHint", "widget:Widget_AutoButtonHint_C")],
    "Scrollbox": [("mScrollableContent", "widget:NamedSlot")],
    "Inventory": [("OnSlotMoved", "dispatcher"), ("mInventoryComponent", "var"), ("mMaxInventoryColumns", "var"), ("mUseSmallSlots", "var"), ("Init", "fn"),
                  ("mSlots", "widget:UniformGridPanel")],
    "InventorySlot": [("mSlotIdx", "var"), ("mCachedInventoryComponent", "var"), ("ShouldGrabllAllOfType", "fn")],
    "FluidTank": [("SetItemDescriptor", "fn"), ("UpdateTankValue", "fn"), ("mTank", "var"), ("mTankRim", "var")],
    "StandbyButton": [("SetStandbyButtonBrush", "fn"), ("mStandbyButton", "widget:Button"), ("mButtonImage", "widget:Image")],
}

failures = 0


def report(ok, what):
    global failures
    failures += 0 if ok else 1
    unreal.log(f"CTN-UI: {'OK     ' if ok else 'MISSING'} {what}")


def asset_file(object_path):
    package = object_path.split(".")[0]
    return os.path.join(CONTENT, package[len("/Game/"):].replace("/", os.sep) + ".uasset")


def in_name_table(data, name):
    return re.search(rb"(?<![A-Za-z0-9_])" + re.escape(name.encode()) + rb"\x00", data) is not None


SOUND_CPP = os.path.join(REPO, "Source", "CargoTubeNetwork", "Private", "CargoTubeSound.cpp")
for key, path in re.findall(r'const TCHAR\* (\w+) = TEXT\("(/Game/[^"]+)"\);', open(SOUND_CPP, encoding="utf-8").read()):
    # Wwise events: the SML project has no cooked copies, so only report; the game log names any that fail.
    unreal.log(f"CTN-UI: sound {key}: {path}")

paths = dict(re.findall(r'const TCHAR\* (\w+) = TEXT\("(/Game/[^"]+)"\);', open(WIDGET_CPP, encoding="utf-8").read()))
unreal.log(f"CTN-UI: {len(paths)} vanilla paths in {os.path.basename(WIDGET_CPP)}")

for key, path in paths.items():
    if not path.endswith("_C"):
        obj = unreal.load_object(None, path)
        report(obj is not None, f"{key}: {path} ({obj.get_class().get_name() if obj else 'not found'})")
        continue
    cls = unreal.load_class(None, path)
    report(cls is not None, f"{key}: {path}")
    if cls is None:
        continue
    data = open(asset_file(path), "rb").read()
    package, gen = path.split(".")
    bp_name = gen[:-2] if gen.endswith("_C") else gen
    for member, kind in CONTRACT.get(key, []):
        if kind.startswith("widget:"):
            widget = unreal.find_object(None, f"{package}.{bp_name}:WidgetTree.{member}")
            want = kind.split(":", 1)[1]
            got = widget.get_class().get_name() if widget else None
            report(got == want, f"{key}.{member} is a {want} widget (found {got})")
        else:
            report(in_name_table(data, member), f"{key}.{member} ({kind})")

for key in CONTRACT:
    if key not in paths:
        report(False, f"{key}: no path in the C++ (contract out of date)")

unreal.log(f"CTN-UI: done, {failures} missing")
