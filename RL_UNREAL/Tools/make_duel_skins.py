"""Rebind the duel's two free character models (grab3d.com, CC0, Meshy rig) to the UE5 mannequin skeleton.

The source's vertices are moved from its own bind pose to SKM_Quinn's reference pose and its weights are renamed to the
mannequin's bones, so the result plays every animation as it is and keeps the gameplay bones, the sockets and the sword.
usage: make_duel_skins.py <folder with samurai/samurai.glb and ninja/ninja.glb> <output folder>
quinn_ref.json: SKM_Quinn's reference pose in component space (name, parent, position, rotation, scale).
Then Tools/import_duel_skins.py in the editor."""
import io, json, os, struct, sys
import numpy as np

CT = {5121: np.uint8, 5123: np.uint16, 5125: np.uint32, 5126: np.float32}
NC = {'SCALAR': 1, 'VEC2': 2, 'VEC3': 3, 'VEC4': 4, 'MAT4': 16}
REF = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'quinn_ref.json')))
BONES = [r[0] for r in REF]; IDX = {n: i for i, n in enumerate(BONES)}
T = {r[0]: np.array(r[2]) for r in REF}
SIDES = (('Left', 'l'), ('Right', 'r'))
# k: overall size; chest: width of the torso; hand: size of a hand without finger bones
SET = {'samurai': dict(k=1.07, chest=1.0), 'ninja': dict(k=1.03, chest=0.95, hand=0.9)}


def load(p):
    b = open(p, 'rb').read(); n = struct.unpack('<I', b[12:16])[0]; j = json.loads(b[20:20 + n]); B = b[28 + n:]
    def acc(i):
        a = j['accessors'][i]; v = j['bufferViews'][a['bufferView']]; d = np.dtype(CT[a['componentType']]); c = NC[a['type']]
        o = v.get('byteOffset', 0) + a.get('byteOffset', 0); s = v.get('byteStride', 0) or d.itemsize * c
        raw = np.frombuffer(B, np.uint8, count=s * (a['count'] - 1) + d.itemsize * c, offset=o)
        return np.lib.stride_tricks.as_strided(raw, (a['count'], d.itemsize * c), (s, 1)).copy().view(d).reshape(a['count'], c)
    q = j['meshes'][0]['primitives'][0]
    A = {k: acc(v) for k, v in q['attributes'].items()}
    sk = j['skins'][0]; names = [j['nodes'][i]['name'] for i in sk['joints']]
    bind = np.linalg.inv(acc(sk['inverseBindMatrices']).reshape(-1, 4, 4).transpose(0, 2, 1).astype(float))
    joints = {n: (bind[i][:3, 3] * 100)[[0, 2, 1]] for i, n in enumerate(names)}
    img = []
    for i in j['images']:
        v = j['bufferViews'][i['bufferView']]; o = v.get('byteOffset', 0); img.append(B[o:o + v['byteLength']])
    m = j['materials'][0]; src = lambda t: img[j['textures'][t['index']]['source']]
    tex = {'BaseColor': src(m['pbrMetallicRoughness']['baseColorTexture']), 'MetalRough': src(m['pbrMetallicRoughness']['metallicRoughnessTexture']), 'Normal': src(m['normalTexture'])}
    return A, acc(q['indices']).ravel(), names, joints, tex


def unit(v): return v / np.linalg.norm(v)
def swing(a, b):
    """Smallest rotation from direction a to direction b."""
    a, b = unit(a), unit(b); v = np.cross(a, b); c = a @ b
    K = np.array([[0, -v[2], v[1]], [v[2], 0, -v[0]], [-v[1], v[0], 0]])
    return np.eye(3) + K + K @ K / (1 + c)
def segment(s0, s1, t0, t1, k, pre=np.eye(3)):
    """Affine map of a limb: s0 -> t0, s1 -> t1, size k across the limb. pre: a rotation applied first (a finger follows its hand)."""
    d = pre @ (s1 - s0); R = swing(d, t1 - t0); u = unit(t1 - t0); a = np.linalg.norm(t1 - t0) / np.linalg.norm(d)
    M = (k * np.eye(3) + (a - k) * np.outer(u, u)) @ R @ pre
    return M, t0 - M @ s0
def frame(d, side):
    x = unit(d); z = unit(np.cross(x, side)); return np.stack([x, np.cross(z, x), z], 1)


def rebind(name, folder):
    o = SET[name]; k = o['k']; A, idx, names, J, tex = load(f'{folder}/{name}/{name}.glb')
    P = A['POSITION'][:, [0, 2, 1]].astype(float) * 100; N = A['NORMAL'][:, [0, 2, 1]].astype(float)
    W = np.zeros((len(P), len(names)))
    for c in range(4): np.add.at(W, (np.arange(len(P)), A['JOINTS_0'][:, c]), A['WEIGHTS_0'][:, c])
    W /= W.sum(1, keepdims=True)
    fingers = 'LeftHandIndex1' in J
    M = {}   # source bone -> affine (3x3, offset)
    # Torso, neck, head: straight up in both poses, so only heights, width and lean change.
    hip = (J['LeftUpLeg'] + J['RightUpLeg']) / 2; sh = (J['LeftArm'] + J['RightArm']) / 2
    hipT = (T['thigh_l'] + T['thigh_r']) / 2; shT = (T['upperarm_l'] + T['upperarm_r']) / 2
    up = (shT[2] - hipT[2]) / (sh[2] - hip[2]); lean = ((shT[1] - k * sh[1]) - (hipT[1] - k * hip[1])) / (sh[2] - hip[2])
    Mt = np.array([[k * o['chest'], 0, 0], [0, k, lean], [0, 0, up]]); src = np.array([0, hip[1], hip[2]])
    for b in ('Hips', 'Spine02', 'Spine01', 'Spine', 'LeftShoulder', 'RightShoulder'): M[b] = (Mt, np.array([0, hipT[1], hipT[2]]) - Mt @ src)
    neck = M['Spine'][0] @ J['neck'] + M['Spine'][1]
    for b in ('neck', 'Head', 'head_end', 'headfront'): M[b] = (np.eye(3) * k, neck - k * J['neck'])
    foot = {}
    for S, s in SIDES:
        M[S + 'Arm'] = segment(J[S + 'Arm'], J[S + 'ForeArm'], T['upperarm_' + s], T['lowerarm_' + s], k)
        M[S + 'ForeArm'] = segment(J[S + 'ForeArm'], J[S + 'Hand'], T['lowerarm_' + s], T['hand_' + s], k)
        h, hT = J[S + 'Hand'], T['hand_' + s]; dT = T['middle_01_' + s] - hT; sideT = T['index_01_' + s] - T['pinky_01_' + s]
        if fingers:
            d = J[S + 'HandMiddle1'] - h; side = J[S + 'HandIndex1'] - J[S + 'HandPinky1']; kh = np.linalg.norm(dT) / np.linalg.norm(d)
        else:
            q = P[W[:, names.index(S + 'Hand')] > .9] - h; far = q[np.linalg.norm(q, axis=1) > 8]
            d = far.mean(0); e = far - np.outer(far @ unit(d), unit(d)); side = np.linalg.svd(e - e.mean(0), full_matrices=False)[2][0]
            side = side * np.sign(side[1]); kh = o['hand']; print(name, S, 'hand dir', unit(d).round(2), 'side', side.round(2))
        R = frame(dT, sideT) @ frame(d, side).T; M[S + 'Hand'] = (kh * R, hT - kh * R @ h)
        if fingers:
            for f in ('Thumb', 'Index', 'Middle', 'Ring', 'Pinky'):
                j = [J[f'{S}Hand{f}{i}'] for i in (1, 2, 3)]; t = [T[f'{f.lower()}_0{i}_{s}'] for i in (1, 2, 3)]
                for i in (0, 1): M[f'{S}Hand{f}{i + 1}'] = segment(j[i], j[i + 1], t[i], t[i + 1], k, R)
                m2 = M[f'{S}Hand{f}2'][0]; M[f'{S}Hand{f}3'] = (m2, t[2] - m2 @ j[2])
        # The ankle keeps its height over the sole (the sole is at 0 in both poses); the foot only turns to the mannequin's direction.
        a = J[S + 'Foot']; kneeT, footT = T['calf_' + s], T['foot_' + s]; z = a[2] * k
        ankT = kneeT + (footT - kneeT) * (kneeT[2] - z) / (kneeT[2] - footT[2])
        M[S + 'UpLeg'] = segment(J[S + 'UpLeg'], J[S + 'Leg'], T['thigh_' + s], kneeT, k)
        M[S + 'Leg'] = segment(J[S + 'Leg'], a, kneeT, ankT, k)
        d = (J[S + 'ToeBase'] - a) * [1, 1, 0]; dT = (T['ball_' + s] - footT) * [1, 1, 0]
        F = k * swing(d, dT); M[S + 'Foot'] = M[S + 'ToeBase'] = (F, ankT - F @ a)
    # Skin the vertices into the new pose.
    L = np.stack([M[n][0] for n in names]); O = np.stack([M[n][1] for n in names])
    B = np.einsum('vb,bij->vij', W, L); Q = np.einsum('vij,vj->vi', B, P) + W @ O
    Nn = np.einsum('vij,vj->vi', np.linalg.inv(B).transpose(0, 2, 1), N); Nn /= np.linalg.norm(Nn, axis=1, keepdims=True)
    # Weights on the mannequin's bones.
    V = np.zeros((len(P), len(BONES))); col = lambda *n: sum(W[:, names.index(x)] for x in n if x in names)
    def spread(w, bones, at, x):
        x = np.clip(x, at[0], at[-1]); i = np.clip(np.searchsorted(at, x, 'right') - 1, 0, len(at) - 2); at = np.array(at); f = (x - at[i]) / (at[i + 1] - at[i])
        ids = np.array([IDX[b] for b in bones]); r = np.arange(len(x)); np.add.at(V, (r, ids[i]), w * (1 - f)); np.add.at(V, (r, ids[i + 1]), w * f)
    V[:, IDX['pelvis']] += col('Hips')
    sp = ['spine_0%d' % i for i in range(1, 6)]; spread(col('Spine02', 'Spine01', 'Spine'), sp, [T[b][2] for b in sp], Q[:, 2])
    nk = ['neck_01', 'neck_02']; spread(col('neck'), nk, [T[b][2] for b in nk], Q[:, 2]); V[:, IDX['head']] += col('Head', 'head_end', 'headfront')
    for S, s in SIDES:
        V[:, IDX['clavicle_' + s]] += col(S + 'Shoulder')
        for b, (a, t1, t2, e) in {S + 'Arm': ('upperarm', 'upperarm_twist_01', 'upperarm_twist_02', 'lowerarm'), S + 'ForeArm': ('lowerarm', 'lowerarm_twist_02', 'lowerarm_twist_01', 'hand'),
                                  S + 'UpLeg': ('thigh', 'thigh_twist_01', 'thigh_twist_02', 'calf'), S + 'Leg': ('calf', 'calf_twist_02', 'calf_twist_01', 'foot')}.items():
            p, u = T[f'{a}_{s}'], T[f'{e}_{s}'] - T[f'{a}_{s}']; spread(col(b), [f'{x}_{s}' for x in (a, t1, t2)], [0, 1 / 3, 2 / 3], (Q - p) @ u / (u @ u))
        V[:, IDX['foot_' + s]] += col(S + 'Foot'); V[:, IDX['ball_' + s]] += col(S + 'ToeBase')
        if fingers:
            V[:, IDX['hand_' + s]] += col(S + 'Hand')
            for f in ('Thumb', 'Index', 'Middle', 'Ring', 'Pinky'):
                for i in (1, 2, 3): V[:, IDX[f'{f.lower()}_0{i}_{s}']] += col(f'{S}Hand{f}{i}')
        else:
            # No finger bones in the source: each finger vertex follows the mannequin's nearest finger piece.
            w = col(S + 'Hand'); r = np.where(w > 0)[0]; q = Q[r]; seg = [('hand_' + s, T['hand_' + s], (T['middle_01_' + s] + T['ring_01_' + s]) / 2)]
            for f in ('thumb', 'index', 'middle', 'ring', 'pinky'):
                t = [T[f'{f}_0{i}_{s}'] for i in (1, 2, 3)]; t.append(t[2] + (t[2] - t[1]))
                if f != 'thumb': seg.append(('hand_' + s, T['hand_' + s], t[0]))
                seg += [(f'{f}_0{i + 1}_{s}', t[i], t[i + 1]) for i in range(3)]
            D = np.stack([np.linalg.norm(q - (a + np.clip((q - a) @ (b - a) / ((b - a) @ (b - a)), 0, 1)[:, None] * (b - a)), axis=1) for _, a, b in seg], 1)
            g = np.exp(-(D - D.min(1, keepdims=True)) / .35); g /= g.sum(1, keepdims=True)
            for c, (b, _, _) in enumerate(seg): np.add.at(V, (r, np.full(len(r), IDX[b])), w[r] * g[:, c])
    top = np.argsort(-V, 1)[:, :8]; tw = np.take_along_axis(V, top, 1); tw[tw < .004] = 0; tw /= tw.sum(1, keepdims=True); top[tw == 0] = 0
    print(name, 'verts', len(P), 'tris', len(idx) // 3, 'box', Q.min(0).round(1), Q.max(0).round(1), 'edge stretch p99.9', stretch(P, Q, idx, k))
    return Q, Nn, A['TEXCOORD_0'], idx, top, tw, tex


def stretch(P, Q, idx, k):
    t = idx.reshape(-1, 3); e = lambda X: np.linalg.norm(X[t[:, 0]] - X[t[:, 1]], axis=1); r = e(Q) / np.maximum(e(P) * k, .02); return np.percentile(r, [.1, 50, 99.9]).round(2)


def mat(q):
    x, y, z, w = q
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)], [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)], [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])
def mul(a, b):
    ax, ay, az, aw = a; bx, by, bz, bw = b
    return np.array([aw * bx + ax * bw + ay * bz - az * by, aw * by - ax * bz + ay * bw + az * bx, aw * bz + ax * by - ay * bx + az * bw, aw * bw - ax * bx - ay * by - az * bz])


def write(path, name, Q, N, UV, idx, top, tw):
    """glTF: metres, Y up (the importer's x,y,z -> x,z,y and quaternion -x,-z,-y,w)."""
    blob = bytearray(); views = []; accs = []
    def add(a, typ, comp, target=None, box=False):
        while len(blob) % 4: blob.append(0)
        v = {'buffer': 0, 'byteOffset': len(blob), 'byteLength': a.nbytes}
        if target: v['target'] = target
        views.append(v); blob.extend(a.tobytes()); c = {'bufferView': len(views) - 1, 'componentType': comp, 'count': len(a), 'type': typ}
        if box: c['min'] = a.min(0).tolist(); c['max'] = a.max(0).tolist()
        accs.append(c); return len(accs) - 1
    g = lambda X: X[:, [0, 2, 1]].astype(np.float32).copy(order='C')
    at = {'POSITION': add(g(Q / 100), 'VEC3', 5126, 34962, True), 'NORMAL': add(g(N), 'VEC3', 5126, 34962), 'TEXCOORD_0': add(UV.astype(np.float32), 'VEC2', 5126, 34962)}
    for i in (0, 1):
        at[f'JOINTS_{i}'] = add(top[:, 4 * i:4 * i + 4].astype(np.uint16).copy(order='C'), 'VEC4', 5123, 34962); at[f'WEIGHTS_{i}'] = add(tw[:, 4 * i:4 * i + 4].astype(np.float32).copy(order='C'), 'VEC4', 5126, 34962)
    ii = add(idx.astype(np.uint32), 'SCALAR', 5125, 34963)
    qg = lambda q: np.array([-q[0], -q[2], -q[1], q[3]]); nodes = []; ibm = []
    for n, p, t, q, _ in REF:
        t, q = np.array(t), np.array(q) / np.linalg.norm(q); tg, gq = t[[0, 2, 1]] / 100, qg(q); G = np.eye(4); G[:3, :3] = mat(gq); G[:3, 3] = tg; ibm.append(np.linalg.inv(G).T.ravel())
        if p in IDX:
            pt, pq = REF[IDX[p]][2:4]; pq = qg(np.array(pq) / np.linalg.norm(pq)); tg = mat(pq).T @ (tg - np.array(pt)[[0, 2, 1]] / 100); gq = mul(pq * [-1, -1, -1, 1], gq)
        nodes.append({'name': n, 'translation': tg.tolist(), 'rotation': (gq / np.linalg.norm(gq)).tolist()})
    for i, r in enumerate(REF):
        if r[1] in IDX: nodes[IDX[r[1]]].setdefault('children', []).append(i)
    ib = add(np.array(ibm, np.float32), 'MAT4', 5126); nodes.append({'name': name, 'mesh': 0, 'skin': 0})
    while len(blob) % 4: blob.append(0)
    j = {'asset': {'version': '2.0'}, 'scene': 0, 'scenes': [{'nodes': [0, len(REF)]}], 'nodes': nodes, 'materials': [{'name': 'M_' + name}],
         'meshes': [{'name': name, 'primitives': [{'attributes': at, 'indices': ii, 'material': 0}]}], 'skins': [{'joints': list(range(len(REF))), 'skeleton': 0, 'inverseBindMatrices': ib}],
         'accessors': accs, 'bufferViews': views, 'buffers': [{'byteLength': len(blob)}]}
    js = json.dumps(j).encode(); js += b' ' * (-len(js) % 4)
    open(path, 'wb').write(struct.pack('<4sII', b'glTF', 2, 28 + len(js) + len(blob)) + struct.pack('<I4s', len(js), b'JSON') + js + struct.pack('<I4s', len(blob), b'BIN\0') + blob)


if __name__ == '__main__':
    out = sys.argv[2]; os.makedirs(out, exist_ok=True)
    for n in SET:
        Q, N, UV, idx, top, tw, tex = rebind(n, sys.argv[1]); nm = 'SKM_Duel_' + n.capitalize()
        write(f'{out}/{nm}.glb', nm, Q, N, UV, idx, top, tw)
        for t, b in tex.items(): open(f'{out}/T_Duel_{n.capitalize()}_{t}.jpg', 'wb').write(b)
        np.savez(f'{out}/{n}.npz', Q=Q, N=N, UV=UV)
