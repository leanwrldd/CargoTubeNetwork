# Creates the CargoTube Network MAM research tree and its schematics in /CargoTubeNetwork/Research/.
# Re-runnable: existing assets are reused, recompiled and every property re-applied.
# Run through the Python commandlet: Scripts/create_research.ps1. Needs Scripts/import_icons.ps1 first (node icons).
#
# Tree (MAM grid: X = column, Y = row, down):
#                                 Network (2,0)
#        Speed 1     Acceleration 1     Station Modules     Pod Capacity 1     Braking 1     Rest Time 1     row 1
#        Speed 2     Acceleration 2                         Pod Capacity 2     Braking 2     Rest Time 2     row 2
#        Speed 3     Acceleration 3                         Pod Capacity 3     Braking 3     Rest Time 3     row 3
# "Network" unlocks the tube, support and station; "Station Modules" the module. The upgrade lines are read back by
# name in C++ (FCargoTubeSettings::Get, UCargoTubeWorldModule::LoadResearch), so keep the names in step.
# The tree opens once the Hypertube milestone (Schematic_4-4) is bought, where the tubes used to unlock.
import os
import re

import unreal

MOD = "CargoTubeNetwork"
ROOT = f"/{MOD}"
DEST = f"{ROOT}/Research"
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CONSTANTS = os.path.join(REPO, "Source", MOD, "Public", "CargoTubeConstants.h")

HYPERTUBE_MILESTONE = "/Game/FactoryGame/Schematics/Progression/Schematic_4-4.Schematic_4-4_C"
LOGISTICS = "/Game/FactoryGame/Schematics/SchematicCategories/SC_Logistics.SC_Logistics_C"
NODE_CLASS = "/Game/FactoryGame/Schematics/Research/BPD_ResearchTreeNode.BPD_ResearchTreeNode_C"
UNLOCK_RECIPE = "/Game/FactoryGame/Unlocks/BP_UnlockRecipe.BP_UnlockRecipe_C"
UNLOCK_INFO = "/Game/FactoryGame/Unlocks/BP_UnlockInfoOnly.BP_UnlockInfoOnly_C"
PURCHASED_DEP = "/Game/FactoryGame/AvailabilityDependencies/BP_SchematicPurchasedDependency.BP_SchematicPurchasedDependency_C"

# BPD_ResearchTreeNode's mNodeDataStruct (MAMTree_NodeData_Struct) is a user struct; its fields carry GUID suffixes.
F_SCHEMATIC = "Schematic_27_3663A42446FDB4387D0C81AFC23E225B"
F_COORDS = "Coordinates_23_5A3DE6C040C7026EDEA49E9CE8612292"
F_PARENTS = "Parents_20_7A099B96409362536B743BA1CC77C234"
F_CHILDREN = "ChildrenAndRoads_34_758C9E0D4F09DAF4BBAD309358952A0A"
F_UNHIDDEN_BY = "UnhiddenBy_38_909B07D7461225A33C48A68A7139FE63"
F_TO_UNHIDE = "NodesToUnhide_33_A6E465554D49C98EE2A0ECB493BE5CBA"
F_POINTS = "Points_10_9533B9104470D8E053E7ACA5C4C9F865"
F_X = "X_2_3FF107F84D30EB52DD50898C7D2CAD67"
F_Y = "Y_4_F18C5B824136D7759146338CAA496F0A"

lib = unreal.EditorAssetLibrary
tools = unreal.AssetToolsHelpers.get_asset_tools()


def log(msg):
    unreal.log(f"CTN: {msg}")


def constant(name):
    text = open(CONSTANTS, encoding="utf-8").read()
    expr = re.search(r"\b" + name + r"\s*=\s*([^;]+);", text).group(1)
    expr = re.sub(r"(\d+\.?\d*)f\b", r"\1", expr)
    return float(eval(re.sub(r"[A-Za-z_]\w*", lambda m: repr(constant(m.group(0))), expr)))


def table(name):
    """A constexpr array from CargoTubeConstants.h, e.g. ResearchSpeedScale[] = { 1.f, 1.5f, 2.f, 3.f }."""
    text = open(CONSTANTS, encoding="utf-8").read()
    body = re.search(r"\b" + name + r"\[\]\s*=\s*\{([^}]*)\}", text).group(1)
    return [float(re.sub(r"f$", "", v.strip())) for v in body.split(",")]


def find(path):
    name = path.rsplit("/", 1)[1]
    asset = lib.load_asset(path) if lib.does_asset_exist(path) else None
    return asset or unreal.load_object(None, f"{path}.{name}")


def create_blueprint(name, parent):
    bp = find(f"{DEST}/{name}")
    if bp is None:
        factory = unreal.BlueprintFactory()
        factory.set_editor_property("parent_class", parent)
        bp = tools.create_asset(name, DEST, None, factory)
    # Compile first: properties set on the CDO after this are kept, a later compile would rebuild the CDO.
    unreal.BlueprintEditorLibrary.compile_blueprint(bp)
    return bp


def cdo(bp):
    return unreal.get_default_object(bp.generated_class())


def save(asset):
    lib.save_loaded_asset(asset, only_if_is_dirty=False)


def part(name):
    """Part descriptor by its internal name (Steel Beam is SteelPlate, Encased Industrial Beam SteelPlateReinforced)."""
    cls = unreal.load_class(None, f"/Game/FactoryGame/Resource/Parts/{name}/Desc_{name}.Desc_{name}_C")
    if cls is None:
        raise RuntimeError(f"part {name} not found")
    return cls


def amount(cls, n):
    a = unreal.ItemAmount()
    a.set_editor_property("item_class", cls)
    a.set_editor_property("amount", n)
    return a


def brush(tex):
    b = unreal.SlateBrush()
    b.import_text(f"(ImageSize=(X=256,Y=256),ResourceObject=\"{tex.get_path_name()}\")")
    return b


def texture(base, size):
    t = find(f"{ROOT}/Icons/{base}_{size}")
    if t is None:
        unreal.log_error(f"CTN: {ROOT}/Icons/{base}_{size} missing; run Scripts/import_icons.ps1 first")
    return t


def recipe(name):
    return unreal.load_class(None, f"{ROOT}/{name}.{name}_C")


node_cls = unreal.load_class(None, NODE_CLASS)
unlock_recipe_cls = unreal.load_class(None, UNLOCK_RECIPE)
unlock_info_cls = unreal.load_class(None, UNLOCK_INFO)
purchased_cls = unreal.load_class(None, PURCHASED_DEP)
schematic_parent = unreal.load_class(None, "/Script/FactoryGame.FGSchematic")

# --- what each node costs and does ---------------------------------------------------------------
# Base values = the mod settings defaults (CargoTubeSettings.h), used only for the numbers in the texts.
base_speed = 100.0         # km/h
base_seconds = 30.0        # 0 to top speed
base_stacks = 1
base_braking = 13.0        # m/s^2
base_rest = 30.0           # s, rest at every stop
speed_scale = table("ResearchSpeedScale")
accel_divisor = table("ResearchAccelTimeDivisor")
stacks_scale = [int(v) for v in table("ResearchPodStacksScale")]
braking_scale = table("ResearchBrakingScale")
rest_divisor = table("ResearchRestDivisor")
SETTINGS_NOTE = "\n\nNumbers are for the default mod settings; the settings are the base these upgrades build on."


def num(v):
    return f"{v:.1f}".rstrip("0").rstrip(".")


def plural(n, word):
    return f"{n} {word}" + ("" if n == 1 else "s")


def upgrade_text(line, level):
    """(title, description): the description opens with exactly what this level changes."""
    if line == "Speed":
        before, after = base_speed * speed_scale[level - 1], base_speed * speed_scale[level]
        return (f"Pod Top Speed {level}",
                f"+{num(after - before)} km/h pod top speed.\n\nTop speed {num(before)} -> {num(after)} km/h."
                f"{SETTINGS_NOTE}")
    if line == "Acceleration":
        before, after = base_seconds / accel_divisor[level - 1], base_seconds / accel_divisor[level]
        return (f"Pod Acceleration {level}",
                f"Pods reach top speed {num(before - after)} s sooner.\n\n0 to top speed in {num(before)} -> "
                f"{num(after)} s.{SETTINGS_NOTE}")
    if line == "PodCapacity":
        before, after = base_stacks * stacks_scale[level - 1], base_stacks * stacks_scale[level]
        return (f"Pod Cargo Capacity {level}",
                f"Pod cargo capacity increased by {plural(after - before, 'stack')}.\n\n"
                f"{plural(before, 'stack')} -> {plural(after, 'stack')} per pod.{SETTINGS_NOTE}")
    if line == "RestTime":
        before, after = base_rest / rest_divisor[level - 1], base_rest / rest_divisor[level]
        return (f"Pod Rest Time {level}",
                f"Pods rest {num(before - after)} s less at each stop.\n\nRest after loading and after unloading "
                f"{num(before)} -> {num(after)} s.{SETTINGS_NOTE}")
    before, after = base_braking * braking_scale[level - 1], base_braking * braking_scale[level]
    return (f"Pod Braking {level}",
            f"+{num(after - before)} m/s^2 pod braking: pods slow down harder for stations and for the pod ahead.\n\n"
            f"Braking {num(before)} -> {num(after)} m/s^2.{SETTINGS_NOTE}")


LINES = {   # line -> (column, icon, [(cost, seconds) per level])
    "Speed": (0, "IC_CargoPod", [
        ([(part("Rotor"), 100), (part("Motor"), 25)], 120),
        ([(part("Computer"), 25), (part("ModularFrameHeavy"), 25)], 240),
        ([(part("ComputerSuper"), 10), (part("MotorLightweight"), 10)], 480),
    ]),
    "Acceleration": (1, "IC_CargoPod", [
        ([(part("Stator"), 100), (part("ElectromagneticControlRod"), 50)], 120),
        ([(part("HighSpeedConnector"), 50), (part("Motor"), 50)], 240),
        ([(part("MotorLightweight"), 10), (part("CoolingSystem"), 50)], 480),
    ]),
    "PodCapacity": (3, "IC_CargoPod", [
        ([(part("Rubber"), 200), (part("SteelPlateReinforced"), 50)], 120),   # Encased Industrial Beam
        ([(part("ModularFrameHeavy"), 25), (part("AluminumCasing"), 200)], 240),
        ([(part("ModularFrameFused"), 25), (part("ModularFrameLightweight"), 10)], 480),
    ]),
    "Braking": (4, "IC_CargoPod", [
        ([(part("SteelPlate"), 200), (part("ModularFrame"), 50)], 120),   # Steel Beam
        ([(part("ModularFrameHeavy"), 25), (part("Plastic"), 400)], 240),
        ([(part("ModularFrameFused"), 25), (part("AluminumPlateReinforced"), 100)], 480),
    ]),
    "RestTime": (5, "IC_CargoPod", [
        ([(part("Stator"), 50), (part("Plastic"), 200)], 120),
        ([(part("Computer"), 25), (part("AluminumCasing"), 200)], 240),
        ([(part("ComputerSuper"), 10), (part("CoolingSystem"), 50)], 480),
    ]),
}


def make_schematic(name, title, description, cost, seconds, unlocks, icon_base):
    bp = create_blueprint(name, schematic_parent)
    d = cdo(bp)
    d.set_editor_property("m_type", unreal.SchematicType.EST_MAM)
    d.set_editor_property("m_display_name", unreal.Text(title))
    d.set_editor_property("m_description", unreal.Text(description))
    d.set_editor_property("m_schematic_category", unreal.load_class(None, LOGISTICS))
    d.set_editor_property("m_tech_tier", 0)
    d.set_editor_property("m_cost", [amount(c, n) for c, n in cost])
    d.set_editor_property("m_time_to_complete", float(seconds))
    d.set_editor_property("m_unlocks", unlocks(d))
    d.set_editor_property("m_schematic_icon", brush(texture(icon_base, 256)))
    d.set_editor_property("m_small_schematic_icon", texture(icon_base, 64))
    d.set_editor_property("m_include_in_builds", unreal.IncludeInBuilds.IIB_PUBLIC_BUILDS)
    save(bp)
    log(f"{name}: {title}, {seconds:.0f} s, cost " + ", ".join(f"{n}x {c.get_name()}" for c, n in cost))
    return bp


def recipe_unlock(*names):
    def make(outer):
        u = unreal.new_object(unlock_recipe_cls, outer=outer)
        u.set_editor_property("m_recipes", [recipe(n) for n in names])
        return [u]
    return make


def info_unlock(title, description, icon_base):
    def make(outer):
        u = unreal.new_object(unlock_info_cls, outer=outer)
        u.set_editor_property("m_unlock_name", unreal.Text(title))
        u.set_editor_property("m_unlock_description", unreal.Text(description))
        u.set_editor_property("m_unlock_icon_big", texture(icon_base, 256))
        u.set_editor_property("m_unlock_icon_small", texture(icon_base, 64))
        return [u]
    return make


# --- schematics ----------------------------------------------------------------------------------
nodes = []   # (schematic bp, (x, y), parent (x, y) or None)
network = make_schematic(
    "Research_CargoTube_Network", "CargoTube Network",
    "Dual-lane cargo tubes, their supports and junctions, and stations whose self-propelled pods carry items or fluids "
    "between them.",
    [(part("Motor"), 25), (part("ElectromagneticControlRod"), 50), (part("Plastic"), 200)], 60,
    recipe_unlock("Recipe_CargoTube", "Recipe_CargoTubeSupport", "Recipe_CargoTubeStation", "Recipe_CargoTubeJunction", "Recipe_CargoTubeJunctionBottom",
                  "Recipe_CargoTubeFluidStation"), "IC_CargoTube")
nodes.append((network, (2, 0), None))
modules = make_schematic(
    "Research_CargoTube_StationModules", "Cargo Tube Station Modules",
    "Stackable station modules: each adds inventory slots, a port of its own (belt, or pipe on a fluid station), "
    "and one more pod.",
    [(part("ModularFrame"), 50), (part("Rubber"), 100), (part("ElectromagneticControlRod"), 25)], 120,
    recipe_unlock("Recipe_CargoTubeStationModule", "Recipe_CargoTubeFluidStationModule"), "IC_CargoTubeStationModule")
nodes.append((modules, (2, 1), (2, 0)))

for line, (column, icon_base, levels) in LINES.items():
    for i, (cost, seconds) in enumerate(levels):
        level = i + 1
        title, description = upgrade_text(line, level)
        bp = make_schematic(f"Research_CargoTube_{line}{level}", title, description, cost, seconds,
                            info_unlock(title, description, icon_base), icon_base)
        nodes.append((bp, (column, level), (2, 0) if level == 1 else (column, level - 1)))


# --- tree ----------------------------------------------------------------------------------------
def coord(xy):
    return f"({F_X}={xy[0]},{F_Y}={xy[1]})"


def node_text(bp, xy, parent):
    # road to each child: across along the parent's row, then down the child's column
    children = [c_xy for _, c_xy, p in nodes if p == xy]
    roads = ",".join(f"({coord(c)}, ({F_POINTS}=({coord((c[0], xy[1]))},{coord(c)})))" for c in children)
    path = bp.generated_class().get_path_name()
    return (f"({F_SCHEMATIC}=\"/Script/Engine.BlueprintGeneratedClass'{path}'\","
            f"{F_COORDS}={coord(xy)},"
            f"{F_PARENTS}=({coord(parent) if parent else ''}),"
            f"{F_CHILDREN}=({roads}),"
            f"{F_UNHIDDEN_BY}=,{F_TO_UNHIDE}=)")


tree = create_blueprint("ResearchTree_CargoTube", unreal.load_class(None, "/Script/FactoryGame.FGResearchTree"))
t = cdo(tree)
tree_nodes = []
for bp, xy, parent in nodes:
    n = unreal.new_object(node_cls, outer=t)
    data = n.get_editor_property("mNodeDataStruct")
    text = node_text(bp, xy, parent)
    data.import_text(text)
    n.set_editor_property("mNodeDataStruct", data)
    back = n.get_editor_property("mNodeDataStruct").export_text()
    if bp.generated_class().get_name() not in back:
        unreal.log_error(f"CTN: node {bp.get_name()} did not take its data: {back}")
    tree_nodes.append(n)
t.set_editor_property("m_nodes", tree_nodes)

dep = unreal.new_object(purchased_cls, outer=t)
dep.set_editor_property("m_schematics", [unreal.load_class(None, HYPERTUBE_MILESTONE)])
dep.set_editor_property("m_require_all_schematics_to_be_purchased", True)
t.set_editor_property("m_unlock_dependencies", [dep])
t.set_editor_property("m_pre_unlock_display_name", unreal.Text("Unknown Logistics Research"))
t.set_editor_property("m_display_name", unreal.Text("CargoTube Network"))
t.set_editor_property("m_pre_unlock_description", unreal.Text("Purchase the Hypertubes milestone (Tier 4) to open this research."))
t.set_editor_property("m_post_unlock_description", unreal.Text(
    "Large dual-lane tubes with self-propelled cargo pods. Research the network first, then upgrade pod speed, "
    "acceleration, braking, cargo capacity and rest time."))
t.set_editor_property("m_research_tree_icon", brush(texture("IC_CargoTube", 256)))
t.set_editor_property("m_include_in_builds", unreal.IncludeInBuilds.IIB_PUBLIC_BUILDS)
save(tree)

t = cdo(tree)
log(f"tree: {len(t.get_editor_property('m_nodes'))} nodes, unlock dependency "
    f"{[s.get_name() for s in t.get_editor_property('m_unlock_dependencies')[0].get_editor_property('m_schematics')]}")
for n in t.get_editor_property("m_nodes"):
    log("node " + n.get_editor_property("mNodeDataStruct").export_text())
