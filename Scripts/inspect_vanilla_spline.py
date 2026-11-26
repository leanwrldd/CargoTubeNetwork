# Read-only: dumps how vanilla pipes/hypertubes bend their lightweight instances (mSplineMeshMaterial,
# mSplineInstanceStartDataIndex, material parent chains and graph nodes). Run with inspect_vanilla_spline.ps1.
import unreal

lib = unreal.EditorAssetLibrary
mel = unreal.MaterialEditingLibrary


def log(msg):
    unreal.log(f"CTN-INSPECT: {msg}")


def dump_material(mat, depth=0):
    pad = "  " * depth
    if mat is None:
        log(f"{pad}(none)")
        return
    log(f"{pad}{mat.get_class().get_name()} {mat.get_path_name()}")
    if isinstance(mat, unreal.MaterialInstance):
        try:
            for p in mel.get_scalar_parameter_names(mat):
                log(f"{pad}  scalar {p} = {mel.get_material_instance_scalar_parameter_value(mat, p)}")
            for p in mel.get_static_switch_parameter_names(mat):
                log(f"{pad}  switch {p} = {mel.get_material_instance_static_switch_parameter_value(mat, p)}")
        except Exception as e:
            log(f"{pad}  params: {e}")
        dump_material(mat.get_editor_property("parent"), depth + 1)
        return
    if isinstance(mat, unreal.Material):
        try:
            log(f"{pad}  expressions: {mel.get_num_material_expressions(mat)}, usage spline mesh "
                f"{mat.get_editor_property('used_with_spline_meshes')}, instanced "
                f"{mat.get_editor_property('used_with_instanced_static_meshes')}")
            for p in mel.get_scalar_parameter_names(mat):
                log(f"{pad}  scalar {p}")
            for p in mel.get_static_switch_parameter_names(mat):
                log(f"{pad}  switch {p}")
            wpo = mel.get_material_property_input_node(mat, unreal.MaterialProperty.MP_WORLD_POSITION_OFFSET)
            log(f"{pad}  WPO input: {wpo.get_class().get_name() + ' ' + wpo.get_name() if wpo else None}")
            seen = set()

            def walk(node, d):
                if node is None or node.get_name() in seen or d > 12:
                    return
                seen.add(node.get_name())
                extra = ""
                for prop in ("material_function", "index", "data_index", "parameter_name"):
                    try:
                        extra += f" {prop}={node.get_editor_property(prop)}"
                    except Exception:
                        pass
                log(f"{pad}    {'  ' * d}{node.get_class().get_name()} {node.get_name()}{extra}")
                for child in mel.get_inputs_for_material_expression(mat, node):
                    walk(child, d + 1)
            walk(wpo, 0)
        except Exception as e:
            log(f"{pad}  graph: {e}")


for bp_path in ("/Game/FactoryGame/Buildable/Factory/PipeHyper/Build_PipeHyper",
                "/Game/FactoryGame/Buildable/Factory/Pipeline/Build_Pipeline",
                "/Game/FactoryGame/Buildable/Factory/ConveyorBeltMk1/Build_ConveyorBeltMk1",
                "/CargoTubeNetwork/Build_CargoTube"):
    bp = lib.load_asset(bp_path)
    if not bp:
        log(f"{bp_path}: not found")
        continue
    obj = unreal.get_default_object(bp.generated_class())
    log(f"=== {bp_path} ({obj.get_class().get_name()})")
    for prop in ("mSplineMeshMaterial", "mSplineInstanceStartDataIndex", "mMeshLength", "mMesh"):
        try:
            v = obj.get_editor_property(prop)
            log(f"  {prop} = {v.get_path_name() if hasattr(v, 'get_path_name') else v}")
        except Exception as e:
            log(f"  {prop}: {e}")
    try:
        mesh = obj.get_editor_property("mMesh")
        if mesh:
            for i, sm in enumerate(mesh.get_editor_property("static_materials")):
                log(f"  mesh slot {i} {sm.get_editor_property('material_slot_name')}")
                dump_material(sm.get_editor_property("material_interface"), 2)
    except Exception as e:
        log(f"  mesh: {e}")
    try:
        dump_material(obj.get_editor_property("mSplineMeshMaterial"), 1)
    except Exception:
        pass
