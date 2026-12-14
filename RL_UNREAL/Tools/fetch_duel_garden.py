"""Download the garden's materials from Poly Haven (CC0, public API, no login).  usage: fetch_duel_garden.py <folder>"""
import json, os, sys, urllib.request
MODELS = {'island_tree_02': '1k', 'tree_small_02': '1k', 'rock_moss_set_02': '2k', 'fern_02': '1k', 'grass_medium_01': '1k'}
TEXTURES = {'gravel_floor_02': '2k', 'rocky_terrain_02': '2k', 'stone_pathway': '2k', 'white_plaster_02': '2k', 'roof_09': '2k', 'dark_wooden_planks': '2k', 'granular_concrete': '2k'}
SKY = ('belfast_sunset_puresky', '4k')
out = sys.argv[1]; total = 0
def get(url, path=None):
    global total
    assert url.startswith(('https://api.polyhaven.com/', 'https://dl.polyhaven.org/')), url
    b = urllib.request.urlopen(urllib.request.Request(url, headers={'User-Agent': 'asset-fetch/1.0'}), timeout=120).read(); total += len(b)
    if not path: return json.loads(b)
    path = os.path.normpath(os.path.join(out, path)); assert path.startswith(os.path.normpath(out)); os.makedirs(os.path.dirname(path), exist_ok=True); open(path, 'wb').write(b)
for n, r in MODELS.items():
    a = get('https://api.polyhaven.com/files/' + n); f = a['gltf'][r]['gltf']; get(f['url'], f'{n}/{n}.gltf')
    for k, i in f['include'].items(): get(i['url'], f'{n}/{k}')
    for k in ('Alpha', 'leaves_alpha'):   # the glTF's own colour map has no cut-out
        if k in a: get(a[k][r]['jpg']['url'], f"{n}/textures/{n}{'_leaves' if k != 'Alpha' else ''}_alpha_{r}.jpg")
    print(n, round(total / 1e6), flush=True)
for n, r in TEXTURES.items():
    f = get('https://api.polyhaven.com/files/' + n)
    for k, s in (('Diffuse', 'C'), ('nor_dx', 'N'), ('arm', 'M')):
        if k in f: get(f[k][r]['jpg']['url'], f'tex/{n}_{s}.jpg')
        else: print(n, 'has no', k, list(f))
n, r = SKY; get(get('https://api.polyhaven.com/files/' + n)['hdri'][r]['hdr']['url'], f'tex/{n}.hdr')
print('total MB', round(total / 1e6))
