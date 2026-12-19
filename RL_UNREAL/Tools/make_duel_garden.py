"""Model the garden's own pieces (wall, torii, stone lantern, pagoda, hills) as GLB and make the downloaded leaves cut-out.
usage: make_duel_garden.py <folder of fetch_duel_garden.py>.  Units: cm, Z up (Unreal); material slots by name."""
import glob, json, os, struct, sys
import numpy as np

class Model:
    def __init__(s): s.parts = {}
    def tri(s, mat, P, N, UV, I): s.parts.setdefault(mat, []).append((np.asarray(P, float), np.asarray(N, float), np.asarray(UV, float), np.asarray(I, int).reshape(-1, 3)))
    def grid(s, mat, P, out, uv=None, closed=False):
        """A surface from a (rows, cols, 3) grid with smooth normals pointing to `out` (a point it faces away from, or 'up')."""
        P = np.asarray(P, float); r, c = P.shape[:2]
        du = np.gradient(P, axis=1); dv = np.gradient(P, axis=0)
        if closed: du[:, 0] = du[:, -1] = P[:, 1] - P[:, -2]
        N = np.cross(du, dv); L = np.linalg.norm(N, axis=2, keepdims=True); N = N / np.maximum(L, 1e-9)
        ref = np.array([0, 0, 1.]) if isinstance(out, str) else P - np.asarray(out, float)
        if (N * ref).sum() < 0: N = -N
        if uv is None:
            a = np.cumsum(np.r_[0, np.linalg.norm(np.diff(P[r // 2], axis=0), axis=1)]); b = np.cumsum(np.r_[0, np.linalg.norm(np.diff(P[:, c // 2], axis=0), axis=1)])
            uv = np.stack(np.meshgrid(a, b), 2) / 200
        i = np.arange(r * c).reshape(r, c); q = np.stack([i[:-1, :-1], i[:-1, 1:], i[1:, 1:], i[1:, :-1]], -1).reshape(-1, 4)
        s.tri(mat, P.reshape(-1, 3), N.reshape(-1, 3), np.asarray(uv).reshape(-1, 2), np.r_[q[:, [0, 1, 2]], q[:, [0, 2, 3]]])
    def hexa(s, mat, b, t):
        """A box from 4 bottom and 4 top corners (same order)."""
        C = np.array(list(b) + list(t), float); m = C.mean(0)
        for f in ((0, 1, 2, 3), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6), (3, 0, 4, 7)):
            Q = C[list(f)]; n = np.cross(Q[1] - Q[0], Q[2] - Q[0]); n /= np.linalg.norm(n); n = n if n @ (Q.mean(0) - m) > 0 else -n
            u = (Q[1] - Q[0]) / np.linalg.norm(Q[1] - Q[0]); v = np.cross(n, u); s.tri(mat, Q, [n] * 4, np.stack([Q @ u, Q @ v], 1) / 200, [0, 1, 2, 0, 2, 3])
    def box(s, mat, lo, hi):
        (a, b, c), (d, e, f) = lo, hi; q = [(a, b), (d, b), (d, e), (a, e)]; s.hexa(mat, [(*p, c) for p in q], [(*p, f) for p in q])
    def lathe(s, mat, prof, at=(0, 0), n=24, top=None, hard=True):
        """Revolve (radius, z) pairs; top: shift of the axis per cm of height (a leaning column)."""
        a = np.linspace(0, 2 * np.pi, n + 1); prof = np.array(prof, float); lean = np.array(top or (0, 0), float); zm = prof[:, 1].mean()
        ring = lambda r, z: np.stack([at[0] + lean[0] * z + r * np.cos(a), at[1] + lean[1] * z + r * np.sin(a), np.full(n + 1, z)], 1)
        for (r0, z0), (r1, z1) in zip(prof[:-1], prof[1:]): s.grid(mat, [ring(r0, z0), ring(r1, z1)], (at[0] + lean[0] * zm, at[1] + lean[1] * zm, (z0 + z1) / 2 - (np.sign(z1 - zm) if z0 == z1 else 0)), closed=True)
    def rod(s, mat, a, b, r, n=10):
        a, b = np.array(a, float), np.array(b, float); d = (b - a) / np.linalg.norm(b - a); u = np.cross(d, [0, 0, 1.] if abs(d[2]) < .9 else [1., 0, 0]); u /= np.linalg.norm(u); v = np.cross(d, u)
        t = np.linspace(0, 2 * np.pi, n + 1); c = r * (np.outer(np.cos(t), u) + np.outer(np.sin(t), v)); P = np.stack([a + c, b + c]); N = np.stack([c, c]) / r
        i = np.arange(2 * (n + 1)).reshape(2, -1); q = np.stack([i[0, :-1], i[0, 1:], i[1, 1:], i[1, :-1]], -1); L = np.linalg.norm(b - a)
        s.tri(mat, P.reshape(-1, 3), N.reshape(-1, 3), np.stack(np.meshgrid(t * r, [0, L]), 2).reshape(-1, 2) / 200, np.r_[q[:, [0, 1, 2]], q[:, [0, 2, 3]]])
        for e, w in ((a, -d), (b, d)): s.tri(mat, np.r_[[e], e + c], [w] * (n + 2), np.zeros((n + 2, 2)), [(0, k, k + 1) for k in range(1, n + 1)])
    def roof(s, mat, z, half, rise, lift=0.18, inner=.0, rib=24., under='wood'):
        """A hipped roof with a sagging slope, raised corners and tile ribs; half: half width at the eaves."""
        n = 161; t = np.linspace(-1, 1, n); X, Y = np.meshgrid(t, t); r = np.maximum(abs(X), abs(Y)); f = np.clip((1 - r) / (1 - inner), 0, 1)
        corner = (np.minimum(abs(X), abs(Y)) ** 3) * r ** 2 * lift * half; along = np.where(abs(X) > abs(Y), Y, X) * half
        Z = z + rise * (f ** 1.45) + corner + 2.2 * abs(np.cos(along * np.pi / rib)) ** .6 * (f < .985)
        s.grid(mat, np.stack([X * half, Y * half, Z], 2), 'up'); g = slice(None, None, 20)
        low = np.stack([X * half * .985, Y * half * .985, z - 9 + corner + rise * .35 * f], 2)[g, g]; s.tri(under, *flip(low))
        for k in range(4):   # the eaves' edge
            c, w = np.cos(k * np.pi / 2), np.sin(k * np.pi / 2); e = np.stack([t * half, np.full(n, half), Z[-1]], 1); h = e.copy(); h[:, 2] = z - 9 + corner[-1]; h[:, :2] *= .985
            R = np.array([[c, -w, 0], [w, c, 0], [0, 0, 1]]); s.grid(mat, np.stack([e, h]) @ R.T, (0, 0, z))
    def save(s, path, name):
        blob = bytearray(); views, accs, prims = [], [], []
        def add(a, typ, comp, target, box=False):
            while len(blob) % 4: blob.append(0)
            views.append({'buffer': 0, 'byteOffset': len(blob), 'byteLength': a.nbytes, 'target': target}); blob.extend(a.tobytes())
            accs.append({'bufferView': len(views) - 1, 'componentType': comp, 'count': len(a), 'type': typ, **({'min': a.min(0).tolist(), 'max': a.max(0).tolist()} if box else {})}); return len(accs) - 1
        total = 0
        for m, L in s.parts.items():
            P = np.concatenate([x[0] for x in L])[:, [0, 2, 1]] / 100; N = np.concatenate([x[1] for x in L])[:, [0, 2, 1]]; o = np.cumsum([0] + [len(x[0]) for x in L])
            I = np.concatenate([x[3] + k for x, k in zip(L, o)]); n = np.cross(P[I[:, 1]] - P[I[:, 0]], P[I[:, 2]] - P[I[:, 0]]); bad = (n * N[I].sum(1)).sum(1) < 0; I[bad] = I[bad][:, [0, 2, 1]]; total += len(I)
            f = lambda a, t=np.float32: np.ascontiguousarray(a, dtype=t)
            prims.append({'material': len(prims), 'indices': add(f(I.ravel(), np.uint32), 'SCALAR', 5125, 34963), 'attributes': {'POSITION': add(f(P), 'VEC3', 5126, 34962, True), 'NORMAL': add(f(N), 'VEC3', 5126, 34962), 'TEXCOORD_0': add(f(np.concatenate([x[2] for x in L])), 'VEC2', 5126, 34962)}})
        while len(blob) % 4: blob.append(0)
        j = json.dumps({'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': [0]}], 'nodes': [{'name': name, 'mesh': 0}], 'meshes': [{'name': name, 'primitives': prims}], 'materials': [{'name': m} for m in s.parts], 'accessors': accs, 'bufferViews': views, 'buffers': [{'byteLength': len(blob)}]}).encode(); j += b' ' * (-len(j) % 4)
        open(path, 'wb').write(struct.pack('<4sII', b'glTF', 2, 28 + len(j) + len(blob)) + struct.pack('<I4s', len(j), b'JSON') + j + struct.pack('<I4s', len(blob), b'BIN\0') + blob); print(name, total, 'tris', list(s.parts))

def flip(P):
    r, c = P.shape[:2]; i = np.arange(r * c).reshape(r, c); q = np.stack([i[:-1, :-1], i[:-1, 1:], i[1:, 1:], i[1:, :-1]], -1).reshape(-1, 4)
    return P.reshape(-1, 3), np.tile([0, 0, -1.], (r * c, 1)), P.reshape(-1, 3)[:, :2] / 200, np.r_[q[:, [0, 1, 2]], q[:, [0, 2, 3]]]

def wall(L=400.):
    m = Model(); m.box('stone', (0, -32, -40), (L, 32, 38)); m.box('plaster', (0, -20, 38), (L, 20, 205)); m.box('wood', (0, -24, 205), (L, 24, 222))
    for x in (0., L / 2): m.box('wood', (x - 8, -23.5, 38), (x + 8, 23.5, 205))
    rise, half = 42., 62.
    for s in (-1, 1):
        m.hexa('tile', [(0, 0, 222), (L, 0, 222), (L, s * half, 222), (0, s * half, 222)], [(0, 0, 222 + rise), (L, 0, 222 + rise), (L, s * half, 229), (0, s * half, 229)])
        for x in np.arange(10, L, 20.): m.rod('tile', (x, 0, 224 + rise), (x, s * (half + 2), 230), 5., 8)
    m.box('tile', (0, -9, 222 + rise), (L, 9, 238 + rise)); m.rod('tile', (0, 0, 241 + rise), (L, 0, 241 + rise), 11, 12); return m

def torii():
    m = Model(); H, W = 560., 235.
    for s in (-1, 1):
        m.lathe('red', [(31, 30), (27, H - 60), (0, H - 60)], (0, s * W), top=(0, -s * .045)); m.lathe('black', [(40, -30), (40, 45), (36, 52), (0, 52)], (0, s * W))
    y = np.linspace(-1, 1, 41)
    def beam(mat, half, z0, h, d0, d1, up, slant=0.):
        for a, b in zip(y[:-1], y[1:]):
            q = [(a, up * a ** 4), (b, up * b ** 4)]; x = lambda t, k: t * (half + slant * k)
            m.hexa(mat, [(-d0, x(q[0][0], 0), z0 + q[0][1]), (d0, x(q[0][0], 0), z0 + q[0][1]), (d0, x(q[1][0], 0), z0 + q[1][1]), (-d0, x(q[1][0], 0), z0 + q[1][1])],
                   [(-d1, x(q[0][0], 1), z0 + h + q[0][1]), (d1, x(q[0][0], 1), z0 + h + q[0][1]), (d1, x(q[1][0], 1), z0 + h + q[1][1]), (-d1, x(q[1][0], 1), z0 + h + q[1][1])])
    beam('red', 330, H - 62, 34, 26, 26, 34); beam('red', 352, H - 28, 30, 30, 34, 38, 8); beam('black', 366, H + 2, 14, 42, 38, 40, 8)
    m.box('red', (-13, -300, H - 165), (13, 300, H - 130)); m.box('red', (-11, -24, H - 130), (11, 24, H - 60)); m.box('black', (-16, -30, H - 128), (16, 30, H - 66)); m.box('gold', (-17.5, -22, H - 121), (17.5, 22, H - 73))
    return m

def lantern():
    m = Model(); m.lathe('stone', [(46, -20), (46, 12), (40, 20), (0, 20)], n=6); m.lathe('stone', [(26, 20), (17, 30), (14, 70), (17, 112), (27, 122)], n=20); m.lathe('stone', [(27, 122), (42, 134), (42, 146), (0, 146)], n=6)
    for k in range(6):
        a = k * np.pi / 3; m.lathe('stone', [(4.5, 146), (4.5, 184)], (26 * np.cos(a), 26 * np.sin(a)), n=6)
    m.lathe('glow', [(19, 147), (19, 183)], n=6); m.lathe('stone', [(0, 183), (30, 183), (58, 186), (60, 194), (34, 208), (12, 220), (0, 220)], n=6); m.lathe('stone', [(9, 219), (14, 228), (9, 238), (0, 248)], n=14); return m

def pagoda():
    m = Model(); z = 0.; m.box('stone', (-620, -620, -100), (620, 620, 90)); z = 90.
    for i in range(5):
        b = 430 - 48 * i; e = 760 - 70 * i; h = 330 - 22 * i
        m.box('red', (-b, -b, z), (b, b, z + h))
        for s in (-1, 1):
            for k in (-1, 0, 1):
                for ax in (0, 1):
                    c = [0, 0]; c[ax] = s * b; c[1 - ax] = k * b * .62; w = [0, 0]; w[ax] = 7; w[1 - ax] = b * .22
                    m.box('glow' if i < 2 and k == 0 else 'plaster', (c[0] - w[0], c[1] - w[1], z + 50), (c[0] + w[0], c[1] + w[1], z + h - 70))
        m.box('wood', (-b - 70, -b - 70, z + h - 40), (b + 70, b + 70, z + h)); m.box('wood', (-b - 150, -b - 150, z + h), (b + 150, b + 150, z + h + 22))
        m.roof('tile', z + h + 30, e, 250 if i < 4 else 420, inner=.0 if i == 4 else .35, rib=34.); z += h + 190
    m.lathe('gold', [(16, z + 200), (12, z + 900), (0, z + 930)], n=10)
    for k in range(9): m.lathe('gold', [(0, z + 330 + 55 * k), (52 - 3.5 * k, z + 330 + 55 * k), (52 - 3.5 * k, z + 340 + 55 * k), (0, z + 340 + 55 * k)], n=20)
    return m

def hills(seed=3):
    """Ridges all round, 260 to 620 m away; two rows so that the haze sets them apart."""
    m = Model(); g = np.random.default_rng(seed); a = np.linspace(0, 2 * np.pi, 1801)
    for R, H in ((26000., 3600.), (42000., 8200.)):
        h = sum(g.uniform(.5, 1) / k ** 1.05 * np.cos(k * a + g.uniform(0, 6.3)) for k in (2, 3, 5, 7, 11, 13, 19, 29, 41, 67, 97)); h = (h - h.min()) / (h.max() - h.min()); h = H * (.25 + .75 * h)
        rows = []
        ph = g.uniform(0, 6.3, (5, 2))
        for t in np.linspace(0, 1, 40):   # wooded slopes: folds that run down from the ridge, and a ragged tree line
            rr = R + 14000 * t; fold = sum(abs(np.sin(k * a + ph[i, 0] + 1.7 * np.sin(5 * t + ph[i, 1]))) / (i + 1.5) for i, k in enumerate((31, 53, 83, 127, 190)))
            rows.append(np.stack([rr * np.cos(a), rr * np.sin(a), -300 + h * np.sin(t * np.pi / 2) ** .9 * (1.12 - .17 * fold * (1 - .55 * t)) + g.uniform(0, 110, len(a)) * t], 1)); rows[-1][-1] = rows[-1][0]
        P = np.array(rows); m.grid('hill', P, 'up', uv=P[..., :2] / 6000)
    return m

if __name__ == '__main__':
    d = sys.argv[1]; os.makedirs(d + '/own', exist_ok=True)
    for n, f in dict(Wall=wall, Torii=torii, Lantern=lantern, Pagoda=pagoda, Hills=hills).items(): f().save(f'{d}/own/SM_Garden_{n}.glb', f'SM_Garden_{n}')
    for p in glob.glob(d + '/*/*.gltf'):
        j = json.load(open(p))
        for m in j['materials']:
            if m.get('alphaMode') == 'BLEND': m['alphaMode'] = 'MASK'; m['alphaCutoff'] = .4
        json.dump(j, open(p, 'w'))
