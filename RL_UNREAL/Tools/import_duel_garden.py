"""Run in the editor: import the garden (fetch_duel_garden.py, make_duel_garden.py) into /Game/DuelPlay/Garden and build Lvl_DuelGarden.
SRC: the folder.  STEPS: 'assets', 'materials', 'level' (any of them).  Works from a Slate tick, see import_duel_skins.py."""
import glob, math, os, random, traceback, unreal
DST = '/Game/DuelPlay/Garden'; LEVEL = '/Game/DuelPlay/Lvl_DuelGarden'; HOME = '/Game/CombatSandbox/Lvl_BossDuel'
tools = unreal.AssetToolsHelpers.get_asset_tools(); lib = unreal.EditorAssetLibrary; mel = unreal.MaterialEditingLibrary
P = unreal.MaterialProperty; S = unreal.MaterialSamplerType; X = unreal
TC = unreal.TextureCompressionSettings

def task(f, name, folder, options=None):
    t = unreal.AssetImportTask(); t.filename = f; t.destination_path = folder; t.destination_name = name; t.automated = True; t.replace_existing = True; t.save = False
    if options: t.options = options
    tools.import_asset_tasks([t]); return [str(p) for p in t.imported_object_paths]

def texture(f, name, kind):
    task(f, name, DST); x = unreal.load_asset(f'{DST}/{name}')
    if kind != 'SKY':
        x.set_editor_property('srgb', kind == 'C'); x.set_editor_property('compression_settings', {'C': TC.TC_DEFAULT, 'M': TC.TC_MASKS, 'A': TC.TC_MASKS, 'N': TC.TC_NORMALMAP}[kind])
    return x

def assets():
    for f in glob.glob(SRC + '/tex/*.jpg'): n = os.path.basename(f)[:-4]; texture(f, 'T_' + n, n[-1])
    texture(glob.glob(SRC + '/tex/*.hdr')[0], 'T_Sky', 'SKY')
    for f in glob.glob(SRC + '/own/*.glb') + glob.glob(SRC + '/*/*.gltf'):
        own = f.endswith('.glb'); n = os.path.basename(f).rsplit('.', 1)[0]
        p = unreal.InterchangeGenericAssetsPipeline(); p.mesh_pipeline.import_skeletal_meshes = False; p.mesh_pipeline.combine_static_meshes = False; p.mesh_pipeline.build_nanite = 'Hills' not in n; p.mesh_pipeline.collision = False
        p.material_pipeline.import_materials = False; p.material_pipeline.texture_pipeline.import_textures = False; p.animation_pipeline.import_animations = False
        p.common_meshes_properties.recompute_normals = False; p.common_meshes_properties.recompute_tangents = True
        s = unreal.InterchangePipelineStackOverride(); s.add_pipeline(p); print(n, task(f, n if own else '', DST, s))
    plants()

def plants():
    for f in glob.glob(SRC + '/*/*.gltf'):
        if True:
            for q in glob.glob(os.path.dirname(f) + '/textures/*'):
                b = os.path.basename(q); k = 'C' if '_diff_' in b else 'A' if '_alpha_' in b else 'N' if '_nor_gl' in b else 'M' if '_arm_' in b or '_rough_' in b else None
                if k: texture(q, 'T_' + b.split('_diff_')[0].split('_nor_gl')[0].split('_arm_')[0].split('_rough_')[0].split('_alpha_')[0] + '_' + k, k)
                if k == 'N': unreal.load_asset('%s/T_%s_N' % (DST, b.split('_nor_gl')[0])).set_editor_property('flip_green_channel', True)
                if k is None: print('unused', b)
    lib.save_directory(DST, True, True)

def master(name, build, **props):
    path = f'{DST}/{name}'; m = unreal.load_asset(path) if lib.does_asset_exist(path) else tools.create_asset(name, DST, unreal.Material, unreal.MaterialFactoryNew())
    mel.delete_all_material_expressions(m)
    for k, v in props.items(): m.set_editor_property(k, v)
    build(m, lambda c, y=0, **kw: node(m, c, y, **kw)); mel.recompile_material(m); return m
def node(m, cls, y, **kw):
    e = mel.create_material_expression(m, getattr(unreal, 'MaterialExpression' + cls), -600, y)
    for k, v in kw.items(): e.set_editor_property(k, v)
    return e
def link(a, b, pin='', out=''): mel.connect_material_expressions(a, out, b, pin)

def surface(world):
    def build(m, n):
        tile = n('ScalarParameter', parameter_name='Tile', default_value=200. if world else 1.)
        if world:
            w = n('WorldPosition'); mk = n('ComponentMask', r=True, g=True, b=False, a=False); link(w, mk); uv = n('Divide'); link(mk, uv, 'A'); link(tile, uv, 'B')
        else: t = n('TextureCoordinate'); uv = n('Multiply'); link(t, uv, 'A'); link(tile, uv, 'B')
        g = {}
        for k, s, d in (('C', S.SAMPLERTYPE_COLOR, 'T_granular_concrete_C'), ('N', S.SAMPLERTYPE_NORMAL, 'T_granular_concrete_N'), ('M', S.SAMPLERTYPE_MASKS, 'T_granular_concrete_M')):
            g[k] = n('TextureSampleParameter2D', parameter_name=k, texture=unreal.load_asset(f'{DST}/{d}'), sampler_type=s); link(uv, g[k], 'UVs')
        tint = n('VectorParameter', parameter_name='Tint', default_value=unreal.LinearColor(1, 1, 1, 1)); gray = n('ScalarParameter', parameter_name='Gray', default_value=0.)
        des = n('Desaturation'); link(g['C'], des, '', 'RGB'); link(gray, des, 'Fraction'); mul = n('Multiply'); link(des, mul, 'A'); link(tint, mul, 'B', 'RGB')
        last = mul
        if world:   # large soft patches, so the tiling does not show
            nz = n('Noise', scale=.0016, levels=3, output_min=.72, output_max=1.15); last = n('Multiply'); link(mul, last, 'A'); link(nz, last, 'B')
        if world: sp = n('Constant', r=.12); mel.connect_material_property(sp, '', P.MP_SPECULAR)   # no glare off dry gravel under the low sun
        mel.connect_material_property(last, '', P.MP_BASE_COLOR); mel.connect_material_property(g['N'], 'RGB', P.MP_NORMAL); mel.connect_material_property(g['M'], 'G', P.MP_ROUGHNESS); mel.connect_material_property(g['M'], 'R', P.MP_AMBIENT_OCCLUSION)
    return build
def leaf(m, n):
    g = {k: n('TextureSampleParameter2D', parameter_name=k, texture=unreal.load_asset(f'{DST}/T_fern_02_{k}'), sampler_type=s) for k, s in (('C', S.SAMPLERTYPE_COLOR), ('N', S.SAMPLERTYPE_NORMAL), ('M', S.SAMPLERTYPE_MASKS), ('A', S.SAMPLERTYPE_MASKS))}
    tint = n('VectorParameter', parameter_name='Tint', default_value=unreal.LinearColor(1, 1, 1, 1)); gray = n('ScalarParameter', parameter_name='Gray', default_value=0.)
    des = n('Desaturation'); link(g['C'], des, '', 'RGB'); link(gray, des, 'Fraction'); mul = n('Multiply'); link(des, mul, 'A'); link(tint, mul, 'B', 'RGB')
    mel.connect_material_property(mul, '', P.MP_BASE_COLOR); mel.connect_material_property(mul, '', P.MP_SUBSURFACE_COLOR); mel.connect_material_property(g['N'], 'RGB', P.MP_NORMAL); mel.connect_material_property(g['M'], 'G', P.MP_ROUGHNESS); mel.connect_material_property(g['A'], 'R', P.MP_OPACITY_MASK)
def flat(m, n):
    c = n('VectorParameter', parameter_name='Tint', default_value=unreal.LinearColor(.1, .1, .1, 1)); r = n('ScalarParameter', parameter_name='Rough', default_value=.8); e = n('ScalarParameter', parameter_name='Glow', default_value=0.); mt = n('ScalarParameter', parameter_name='Metal', default_value=0.)
    mu = n('Multiply'); link(c, mu, 'A', 'RGB'); link(e, mu, 'B')
    mel.connect_material_property(c, 'RGB', P.MP_BASE_COLOR); mel.connect_material_property(r, '', P.MP_ROUGHNESS); mel.connect_material_property(mt, '', P.MP_METALLIC); mel.connect_material_property(mu, '', P.MP_EMISSIVE_COLOR)
def sky(m, n):
    w = n('WorldPosition'); o = n('Constant3Vector', constant=unreal.LinearColor(0, 0, -900, 0)); sb = n('Subtract'); link(w, sb, 'A'); link(o, sb, 'B'); no = n('Normalize'); link(sb, no, 'VectorInput')
    rot = n('RotateAboutAxis', normalized_rotation_axis=None) if False else None
    t = n('TextureSampleParameterCube', parameter_name='Sky', texture=unreal.load_asset(f'{DST}/T_Sky'), sampler_type=S.SAMPLERTYPE_LINEAR_COLOR)
    # turn the sky about the vertical so that its sun stands where the light comes from
    a = n('ScalarParameter', parameter_name='Turn', default_value=0.); cs = n('Cosine', period=6.2831853); sn = n('Sine', period=6.2831853); link(a, cs); link(a, sn)
    x, y, z = (n('ComponentMask', r=i == 0, g=i == 1, b=i == 2, a=False) for i in range(3))
    for c in (x, y, z): link(no, c)
    def mul(p, q): e = n('Multiply'); link(p, e, 'A'); link(q, e, 'B'); return e
    s1 = n('Subtract'); link(mul(x, cs), s1, 'A'); link(mul(y, sn), s1, 'B'); a1 = n('Add'); link(mul(x, sn), a1, 'A'); link(mul(y, cs), a1, 'B')
    v = n('AppendVector'); link(s1, v, 'A'); link(a1, v, 'B'); v2 = n('AppendVector'); link(v, v2, 'A'); link(z, v2, 'B'); link(v2, t, 'UVs')
    g = n('ScalarParameter', parameter_name='Bright', default_value=1.); mel.connect_material_property(mul(g, t), '', P.MP_EMISSIVE_COLOR)

def inst(name, parent, tex=None, **kw):
    path = f'{DST}/{name}'; i = unreal.load_asset(path) if lib.does_asset_exist(path) else tools.create_asset(name, DST, unreal.MaterialInstanceConstant, unreal.MaterialInstanceConstantFactoryNew())
    mel.set_material_instance_parent(i, unreal.load_asset(f'{DST}/{parent}'))
    if tex:
        for k in 'CNMA' if parent == 'M_GardenLeaf' else 'CNM': mel.set_material_instance_texture_parameter_value(i, k, unreal.load_asset(f'{DST}/T_{tex}_{k}'))
    for k, v in kw.items():
        if k == 'Tint': mel.set_material_instance_vector_parameter_value(i, k, unreal.LinearColor(*v, 1))
        else: mel.set_material_instance_scalar_parameter_value(i, k, v)
    mel.update_material_instance(i); return i

def materials():
    foliage = unreal.MaterialShadingModel.MSM_TWO_SIDED_FOLIAGE
    master('M_Garden', surface(False), used_with_nanite=True); master('M_GardenGround', surface(True), used_with_nanite=True); master('M_GardenFlat', flat, used_with_nanite=True)
    master('M_GardenLeaf', leaf, used_with_nanite=True, two_sided=True, blend_mode=unreal.BlendMode.BLEND_MASKED, shading_model=foliage)
    master('M_GardenSky', sky, two_sided=True, shading_model=unreal.MaterialShadingModel.MSM_UNLIT, is_sky=True)
    inst('MI_Gravel', 'M_GardenGround', 'gravel_floor_02', Tile=260., Gray=.75, Tint=(.5, .5, .5)); inst('MI_Moss', 'M_GardenGround', 'rocky_terrain_02', Tile=330., Tint=(.55, .62, .45)); inst('MI_Path', 'M_GardenGround', 'stone_pathway', Tile=300., Gray=.6, Tint=(.8, .78, .75))
    inst('MI_stone', 'M_Garden', 'granular_concrete', Tint=(.5, .5, .47)); inst('MI_plaster', 'M_Garden', 'white_plaster_02', Tint=(.95, .9, .8)); inst('MI_wood', 'M_Garden', 'dark_wooden_planks', Tint=(.55, .42, .34)); inst('MI_tile', 'M_Garden', 'granular_concrete', Gray=1., Tint=(.12, .13, .15))
    inst('MI_red', 'M_Garden', 'dark_wooden_planks', Gray=1., Tint=(3.2, .34, .16)); inst('MI_black', 'M_GardenFlat', Tint=(.015, .014, .014), Rough=.45); inst('MI_gold', 'M_GardenFlat', Tint=(.75, .5, .16), Rough=.35, Metal=1.); inst('MI_glow', 'M_GardenFlat', Tint=(1., .45, .13), Glow=14.); inst('MI_hill', 'M_GardenFlat', Tint=(.018, .03, .03), Rough=1.)
    inst('MI_rock', 'M_Garden', 'rock_moss_set_02', Tint=(.8, .85, .78)); inst('MI_fern', 'M_GardenLeaf', 'fern_02'); inst('MI_grass', 'M_GardenLeaf', 'grass_medium_01', Tint=(1.1, 1., .7)); inst('MI_Sky', 'M_GardenSky', Turn=-2.83)   # the picture's sun to yaw 110, where the light comes from
    for t in ('island_tree_02', 'tree_small_02'):
        for x in unreal.AssetRegistryHelpers.get_asset_registry().get_assets_by_path(DST):
            n = str(x.asset_name)
            if n.startswith('T_' + t) and n.endswith('_C'):
                b = n[2:-2]
                if 'lea' in b or 'twig' in b: inst('MI_' + b, 'M_GardenLeaf', b, **(dict(Gray=1., Tint=(3., .36, .14)) if t == 'island_tree_02' else dict(Tint=(.8, .95, .7))))
                else: inst('MI_' + b, 'M_Garden', b)
    for x in unreal.AssetRegistryHelpers.get_asset_registry().get_assets_by_path(DST):
        m = x.get_asset()
        if not isinstance(m, unreal.StaticMesh): continue
        if 'tree' in str(x.asset_name): ns = m.get_editor_property('nanite_settings'); ns.set_editor_property('shape_preservation', unreal.NaniteShapePreservation.PRESERVE_AREA); m.set_editor_property('nanite_settings', ns)   # leaves stay full far away
        for i, s in enumerate(m.static_materials):
            k = str(s.material_slot_name); n = str(x.asset_name)
            if 'rock_moss' in n: k = 'rock'
            elif k == 'tree_small_02_trunk': k = 'tree_small_02'
            elif k == 'tree_small_02_branches': k = 'tree_small_02_branch'
            elif 'fern' in n: k = 'fern'
            elif 'grass' in n: k = 'grass'
            mi = unreal.load_asset(f'{DST}/MI_{k}')
            if mi: m.set_material(i, mi)
            else: print('no material for', n, k)
    lib.save_directory(DST, True, True)

def level():
    les = unreal.get_editor_subsystem(unreal.LevelEditorSubsystem); eas = unreal.get_editor_subsystem(unreal.EditorActorSubsystem)
    if lib.does_asset_exist(LEVEL): les.load_level(LEVEL); [eas.destroy_actor(a) for a in eas.get_all_level_actors() if isinstance(a, (unreal.StaticMeshActor, unreal.Light))]
    else: les.new_level(LEVEL)
    V, R = unreal.Vector, unreal.Rotator; rnd = random.Random(7); count = [0]
    def put(mesh, x, y, z=0., yaw=0., s=1., mat=None, shadow=True, block=False, label=None):
        a = eas.spawn_actor_from_class(unreal.StaticMeshActor, V(x, y, z), R(0, 0, yaw)); c = a.static_mesh_component
        c.set_static_mesh(unreal.load_asset(mesh if mesh.startswith('/') else f'{DST}/{mesh}')); a.set_actor_scale3d(V(*s) if isinstance(s, tuple) else V(s, s, s))
        if mat: c.set_material(0, unreal.load_asset(f'{DST}/{mat}'))
        c.set_editor_property('cast_shadow', shadow)
        if block:
            c.set_collision_profile_name('InvisibleWall'); c.set_collision_response_to_channel(unreal.CollisionChannel.ECC_CAMERA, unreal.CollisionResponseType.ECR_IGNORE); c.set_editor_property('hidden_in_game', True)
        else: c.set_collision_profile_name('NoCollision')
        if label: a.set_actor_label(label)
        count[0] += 1; return a
    plane, cube, ball = ('/Engine/BasicShapes/' + n for n in ('Plane', 'Cube', 'Sphere'))
    AX, AY, WX, WY = 2200., 1800., 2800., 2400.      # the fight's floor; the wall
    put(plane, 0, 0, -2, 0, (900, 900, 1), 'MI_Moss', False, label='Moss'); put(plane, 0, 0, .3, 0, (44, 36, 1), 'MI_Gravel', False, label='Gravel')
    put(plane, -AX - 2900, 0, 1., 0, (58, 5.2, 1), 'MI_Path', False, label='Path')
    put('/Engine/EngineSky/SM_SkySphere' if False else ball, 0, 0, -900, 0, 1600., 'MI_Sky', False, label='Sky'); put('SM_Garden_Hills', 0, 0, 0, 0, 1., None, False, label='Hills')
    for sx, sy, w, d in ((0, AY + 12, AX * 2 + 48, 24), (0, -AY - 12, AX * 2 + 48, 24), (AX + 12, 0, 24, AY * 2), (-AX - 12, 0, 24, AY * 2)): put(cube, sx, sy, 2, 0, (w / 100, d / 100, .24), 'MI_stone')
    for sx, sy, w, d in ((0, AY + 40, 46, 1), (0, -AY - 40, 46, 1), (AX + 40, 0, 1, 38), (-AX - 40, 0, 1, 38)): put(cube, sx, sy, 400, 0, (w, d, 9), None, False, True, 'Edge')
    for i in range(14):
        x = -WX + 400 * i
        put('SM_Garden_Wall', x, WY); put('SM_Garden_Wall', x, -WY)
    for i in range(12):
        y = -WY + 400 * i; put('SM_Garden_Wall', WX, y, 0, 90)
        if abs(y + 200) > 420: put('SM_Garden_Wall', -WX, y, 0, 90)
    put('SM_Garden_Torii', -WX, 0, 0, 0, 1.25); put('SM_Garden_Torii', -WX - 1500, 0, 0, 0, 1.25); put('SM_Garden_Torii', -WX - 3000, 0, 0, 0, 1.25)
    put('SM_Garden_Pagoda', -9800, 2600, 0, 12, 1.15)
    for x, y in ((-2480, -520), (-2480, 520), (2480, -900), (2480, 900), (-900, 2080), (900, 2080), (-900, -2080), (900, -2080)):
        put('SM_Garden_Lantern', x, y, 0, rnd.uniform(0, 60), 1.05)
        l = eas.spawn_actor_from_class(unreal.PointLight, V(x, y, 172)); c = l.point_light_component; c.set_mobility(unreal.ComponentMobility.MOVABLE); c.set_editor_property('intensity_units', unreal.LightUnits.CANDELAS); c.set_intensity(14.); c.set_light_color(unreal.LinearColor(1, .55, .22)); c.set_attenuation_radius(650.); c.set_cast_shadows(False)
    red, green = 'island_tree_02_LOD0', 'tree_small_02_LOD0'
    red = red if lib.does_asset_exist(f'{DST}/{red}') else 'island_tree_02'; green = green if lib.does_asset_exist(f'{DST}/{green}') else 'tree_small_02'
    for m, x, y, s in ((red, -2420, 1980, 2.3), (red, 2430, -2010, 2.1), (green, -2450, -2020, 1.5), (green, 2420, 2020, 1.6), (red, -3700, -1500, 3.2), (red, -4300, 1700, 3.), (red, 300, 3300, 3.3), (red, -1700, -3400, 3.2), (red, 3700, 600, 3.3), (green, 1900, 3500, 2.7), (green, -2100, 3500, 2.6), (green, 1500, -3500, 2.8), (green, 3800, -1700, 2.6), (green, -5600, -1900, 3.), (red, -6100, 1500, 3.3), (red, 3300, 2900, 3.1), (red, 3200, -3000, 3.)):
        put(m, x, y, -8, rnd.uniform(0, 360), s * rnd.uniform(.94, 1.06))
    rocks = [str(a.asset_name) for a in unreal.AssetRegistryHelpers.get_asset_registry().get_assets_by_path(DST) if 'rock_moss_set_02_rock' in str(a.asset_name)]
    tufts = [str(a.asset_name) for a in unreal.AssetRegistryHelpers.get_asset_registry().get_assets_by_path(DST) if 'grass_medium_01_large' in str(a.asset_name) or 'grass_medium_01_mid' in str(a.asset_name)]
    ferns = [str(a.asset_name) for a in unreal.AssetRegistryHelpers.get_asset_registry().get_assets_by_path(DST) if str(a.asset_name).startswith('fern_02')]
    def strip():
        while True:
            x, y = rnd.uniform(-WX + 80, WX - 80), rnd.uniform(-WY + 80, WY - 80)
            if (abs(x) > AX + 60 or abs(y) > AY + 60) and not (x < 0 and abs(y) < 420): return x, y
    for i in range(22):
        x, y = strip(); put(rnd.choice(rocks), x, y, -6, rnd.uniform(0, 360), rnd.uniform(.5, 1.15))
        for k in range(3): put(rnd.choice(ferns), x + rnd.uniform(-90, 90), y + rnd.uniform(-70, 70), -2, rnd.uniform(0, 360), rnd.uniform(.5, .9)) if abs(x) > AX + 100 or abs(y) > AY + 100 else None
    for i in range(330): x, y = strip(); put(rnd.choice(tufts), x, y, -2, rnd.uniform(0, 360), rnd.uniform(.9, 1.7), None, False)
    les.save_current_level(); print('LEVEL actors', count[0], rocks, len(tufts), ferns); les.load_level(HOME)

def tick(_):
    unreal.unregister_slate_post_tick_callback(handle)
    try:
        for s in STEPS: globals()[s]()
        print('GARDEN DONE')
    except Exception: print('GARDEN FAILED', traceback.format_exc())
handle = unreal.register_slate_post_tick_callback(tick)
