"""Run in the editor: import what make_duel_skins.py wrote into /Game/DuelPlay/Skins on the mannequin skeleton.  SRC: its output folder.
The work runs from a Slate tick: called straight from UnrealMCP's run_python, an Interchange import asserts (task graph recursion)."""
import unreal
DST = '/Game/DuelPlay/Skins'
REF = unreal.load_asset('/Game/GhostSamurai_Bundle/Demo/Characters/Mannequins/Meshes/SKM_Quinn')
tools = unreal.AssetToolsHelpers.get_asset_tools(); lib = unreal.EditorAssetLibrary; mel = unreal.MaterialEditingLibrary

def task(f, name, options=None):
    t = unreal.AssetImportTask(); t.filename = f; t.destination_path = DST; t.destination_name = name
    t.automated = True; t.replace_existing = True; t.save = False
    if options: t.options = options
    tools.import_asset_tasks([t]); return [str(p) for p in t.imported_object_paths]

def mesh(name):
    p = unreal.InterchangeGenericAssetsPipeline()
    p.mesh_pipeline.import_static_meshes = False; p.mesh_pipeline.create_physics_asset = False
    p.common_skeletal_meshes_and_animations_properties.skeleton = REF.skeleton
    p.common_skeletal_meshes_and_animations_properties.import_only_animations = False
    p.animation_pipeline.import_animations = False
    p.common_meshes_properties.recompute_normals = False; p.common_meshes_properties.recompute_tangents = True
    p.material_pipeline.import_materials = False; p.material_pipeline.texture_pipeline.import_textures = False
    s = unreal.InterchangePipelineStackOverride(); s.add_pipeline(p)
    print(task(f'{SRC}/SKM_Duel_{name}.glb', f'SKM_Duel_{name}', s))
    m = unreal.load_asset(f'{DST}/SKM_Duel_{name}')
    m.set_editor_property('physics_asset', REF.physics_asset); m.set_editor_property('post_process_anim_blueprint', REF.get_editor_property('post_process_anim_blueprint'))
    return m

def material(name):
    tex = {}
    for t in ('BaseColor', 'MetalRough', 'Normal'):
        task(f'{SRC}/T_Duel_{name}_{t}.jpg', f'T_Duel_{name}_{t}'); x = tex[t] = unreal.load_asset(f'{DST}/T_Duel_{name}_{t}')
        x.set_editor_property('srgb', t == 'BaseColor')
        x.set_editor_property('compression_settings', {'BaseColor': unreal.TextureCompressionSettings.TC_DEFAULT, 'MetalRough': unreal.TextureCompressionSettings.TC_MASKS, 'Normal': unreal.TextureCompressionSettings.TC_NORMALMAP}[t])
        if t == 'Normal': x.set_editor_property('flip_green_channel', True)   # glTF normals point up in green, Unreal's down
    path = f'{DST}/M_Duel_{name}'
    m = unreal.load_asset(path) if lib.does_asset_exist(path) else tools.create_asset(f'M_Duel_{name}', DST, unreal.Material, unreal.MaterialFactoryNew())
    mel.delete_all_material_expressions(m); m.set_editor_property('two_sided', True); m.set_editor_property('used_with_skeletal_mesh', True)
    S = unreal.MaterialSamplerType; P = unreal.MaterialProperty
    def sample(t, kind, y):
        e = mel.create_material_expression(m, unreal.MaterialExpressionTextureSample, -500, y); e.set_editor_property('texture', tex[t]); e.set_editor_property('sampler_type', kind); return e
    c = sample('BaseColor', S.SAMPLERTYPE_COLOR, 0); r = sample('MetalRough', S.SAMPLERTYPE_MASKS, 300); n = sample('Normal', S.SAMPLERTYPE_NORMAL, 600)
    mel.connect_material_property(c, 'RGB', P.MP_BASE_COLOR); mel.connect_material_property(r, 'G', P.MP_ROUGHNESS); mel.connect_material_property(r, 'B', P.MP_METALLIC); mel.connect_material_property(n, 'RGB', P.MP_NORMAL)
    mel.recompile_material(m); return m

def main():
    for name in ('Samurai', 'Ninja'):
        k, mt = mesh(name), material(name)
        k.set_editor_property('materials', [unreal.SkeletalMaterial(material_interface=mt, material_slot_name='Body')])
        print(name, k.skeleton.get_name(), k.get_bounds().box_extent)
    lib.save_directory(DST, only_if_is_dirty=True, recursive=True)
    print('SKINS DONE')

def tick(_):
    unreal.unregister_slate_post_tick_callback(handle); main()
handle = unreal.register_slate_post_tick_callback(tick)
