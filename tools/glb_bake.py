#!/usr/bin/env python3
"""Assa clips de um GLB skinned (CC0) em frames quantizados p/ PS2.

Uso: glb_bake.py Rogue.glb rogue_texture.png saida.h [alvo_tris]
Clips: Idle, Walking_A, Running_A, Jump_Full_Short,
Unarmed_Melee_Attack_Punch_A a 10 fps. Posicao int16 (mm),
cor RGB amostrada da textura com shade da normal assado.

Pipeline de assets (rodada GPT-tudo): decimacao por edge-
collapse protegido na bind pose (weld por posicao, features
pequenas congeladas, custo por comprimento+cor, media por
frame assado) p/ cortar poligonos mantendo silhueta/cor, e
stripify guloso bidirecional em segmentos de ate 165
vertices com restart ADC (primeiros 2 vertices do segmento)
p/ o VU1/GS desenhar triangle strip em vez de lista (3
vert/tri). Segmentos sao preenchidos p/ multiplo de 3 com
vertices ADC duplicados (o microprograma VU1 processa
triplas). Sem alvo (0), mantem a malha original, so
stripifica. Clustering foi testado e rejeitado: aresta
mediana 51mm, celula util deformava olhos/rosto.
"""
import json, struct, sys
import numpy as np
from PIL import Image

CLIPS = ["Idle", "Walking_A", "Running_A", "Jump_Full_Short",
         "Unarmed_Melee_Attack_Punch_A"]
FPS = 10.0

def load_glb(path):
    d = open(path, 'rb').read()
    ln = struct.unpack('<I', d[12:16])[0]
    g = json.loads(d[20:20+ln])
    off = 20 + ln
    bln = struct.unpack('<I', d[off:off+4])[0]
    return g, d[off+8:off+8+bln]

DT = {5120:'i1',5121:'u1',5122:'i2',5123:'u2',5125:'u4',5126:'f4'}
NC = {'SCALAR':1,'VEC2':2,'VEC3':3,'VEC4':4,'MAT4':16}

def accessor(g, buf, i):
    a = g['accessors'][i]; bv = g['bufferViews'][a['bufferView']]
    dt = np.dtype(DT[a['componentType']]); n = NC[a['type']]
    start = bv.get('byteOffset',0) + a.get('byteOffset',0)
    stride = bv.get('byteStride', dt.itemsize*n)
    arr = np.ndarray(shape=(a['count'], n), dtype=dt, buffer=buf,
                     offset=start, strides=(stride, dt.itemsize))
    return np.array(arr)

def quat_mat(q):
    x,y,z,w = q; n = np.sqrt(x*x+y*y+z*z+w*w) or 1
    x,y,z,w = x/n,y/n,z/n,w/n
    return np.array([
        [1-2*(y*y+z*z), 2*(x*y-z*w), 2*(x*z+y*w)],
        [2*(x*y+z*w), 1-2*(x*x+z*z), 2*(y*z-x*w)],
        [2*(x*z-y*w), 2*(y*z+x*w), 1-2*(x*x+y*y)]], dtype=np.float64)

def trs(t, q, s):
    m = np.eye(4); m[:3,:3] = quat_mat(q) @ np.diag(s); m[:3,3] = t
    return m

def sample(times, vals, t, is_quat):
    if t <= times[0]: return vals[0].astype(np.float64)
    if t >= times[-1]: return vals[-1].astype(np.float64)
    i = int(np.searchsorted(times, t)) - 1
    f = (t - times[i]) / max(times[i+1]-times[i], 1e-6)
    a, b = vals[i].astype(np.float64), vals[i+1].astype(np.float64)
    if is_quat:
        if np.dot(a,b) < 0: b = -b
        r = a + (b-a)*f
        return r / (np.linalg.norm(r) or 1)
    return a + (b-a)*f


def decimate_collapse(V, base_col, T, clips, scale, target_tris,
                      freeze_tris=200, max_dcor=80.0):
    """Edge-collapse protegido na bind pose (espaco mm final).
    Weld por posicao -> nos; componentes < freeze_tris congelados
    (olhos/fivela/brincos nao somem); custo len*(1+dcor/32),
    aresta com dcor>max_dcor proibida; centroide ponderado.
    Frames: media pos/cor dos membros originais de cada no final
    (validado cross-frame no prototipo: sem esticar junta)."""
    import heapq, itertools
    Pmm = V * scale * 1000.0
    # weld exato por posicao (mm arredondado)
    key = {}
    inv = np.zeros(len(V), dtype=np.int64)
    for i, p in enumerate(np.round(Pmm).astype(np.int64)):
        k = tuple(p)
        if k not in key:
            key[k] = len(key)
        inv[i] = key[k]
    n = len(key)
    cnt = np.bincount(inv, minlength=n).astype(np.float64)
    P = np.zeros((n, 3)); C = np.zeros((n, 3))
    np.add.at(P, inv, Pmm); np.add.at(C, inv, base_col)
    P /= cnt[:, None]; C /= cnt[:, None]
    T = inv[T]
    T = T[(T[:,0] != T[:,1]) & (T[:,1] != T[:,2]) & (T[:,0] != T[:,2])]
    seen = set(); rows = []
    for t in T:
        k = tuple(sorted(t.tolist()))
        if k not in seen:
            seen.add(k); rows.append(t)
    T = np.array(rows, dtype=np.int64)
    # componentes conexos; congelar os pequenos (features)
    adj = [set() for _ in range(n)]
    for a, b, c in T:
        adj[a].update((b, c)); adj[b].update((a, c)); adj[c].update((a, b))
    comp = -np.ones(n, dtype=np.int64); comps = []
    for s in range(n):
        if comp[s] >= 0:
            continue
        stack = [s]; comp[s] = len(comps); members = []
        while stack:
            v = stack.pop(); members.append(v)
            for w in adj[v]:
                if comp[w] < 0:
                    comp[w] = len(comps); stack.append(w)
        comps.append(members)
    comp_tris = np.bincount(comp[T[:,0]], minlength=len(comps))
    frozen = comp_tris[comp] < freeze_tris
    print(f"weld nos={n} tris={len(T)} componentes={len(comps)}"
          f" congelados={int(frozen.sum())} nos")
    # collapse com heap
    tris = [tuple(t) for t in T]
    alive = np.ones(n, bool); parent = np.arange(n)
    ver = np.zeros(n, dtype=np.int64); wgt = np.ones(n)
    def find(x):
        while parent[x] != x:
            parent[x] = parent[parent[x]]; x = parent[x]
        return x
    heap = []; counter = itertools.count()
    def push(a, b):
        if a == b or frozen[a] or frozen[b]:
            return
        dc = np.linalg.norm(C[a] - C[b])
        if dc > max_dcor:
            return
        d = np.linalg.norm(P[a] - P[b])
        heapq.heappush(heap, (d * (1 + dc / 32.0), next(counter),
                              a, b, ver[a], ver[b]))
    ee = np.vstack([T[:,[0,1]], T[:,[1,2]], T[:,[2,0]]])
    for a, b in np.unique(np.sort(ee, axis=1), axis=0):
        push(int(a), int(b))
    vtris = [set() for _ in range(n)]
    for i, t in enumerate(tris):
        for v in t:
            vtris[v].add(i)
    ntris = len(tris)
    while ntris > target_tris and heap:
        _, _, a, b, va, vb = heapq.heappop(heap)
        a, b = find(a), find(b)
        if a == b or not (alive[a] and alive[b]) or frozen[a] or frozen[b]:
            continue
        if va != ver[a] or vb != ver[b]:
            push(a, b); continue
        if np.linalg.norm(C[a] - C[b]) > max_dcor:
            continue
        w = wgt[a] + wgt[b]
        P[a] = (P[a] * wgt[a] + P[b] * wgt[b]) / w
        C[a] = (C[a] * wgt[a] + C[b] * wgt[b]) / w
        wgt[a] = w
        parent[b] = a; alive[b] = False; ver[a] += 1
        neigh = set()
        for i in list(vtris[a] | vtris[b]):
            if tris[i] is None:
                continue
            t = tuple(a if v == b else v for v in tris[i])
            if len(set(t)) < 3:
                tris[i] = None; ntris -= 1
                for v in set(t):
                    vtris[v].discard(i)
            else:
                tris[i] = t
                for v in t:
                    vtris[v].add(i); neigh.add(v)
        vtris[b] = set()
        for v in neigh:
            if v != a and alive[v]:
                push(a, v)
    T2 = np.array([t for t in tris if t is not None], dtype=np.int64)
    seen = set(); rows = []
    for t in T2:
        k = tuple(sorted(t.tolist()))
        if k not in seen:
            seen.add(k); rows.append(t)
    T2 = np.array(rows, dtype=np.int64)
    used = np.unique(T2)
    remap = -np.ones(n, dtype=np.int64)
    remap[used] = np.arange(len(used))
    # mapa vertice original -> vertice final (p/ media por frame)
    surv = np.array([find(i) for i in range(n)])
    vmap = remap[surv[inv]]
    # orfaos (sobrevivente fora da malha): viram vertices proprios
    orphan = vmap < 0
    V2 = P[used] / (scale * 1000.0)
    C2 = C[used]
    if orphan.any():
        vmap[orphan] = len(V2) + np.arange(int(orphan.sum()))
        V2 = np.vstack([V2, V[orphan]])
        C2 = np.vstack([C2, base_col[orphan]])
    T2 = remap[T2]
    nf = len(V2)
    def aggregate(A):
        out = np.zeros((nf, A.shape[1]), dtype=np.float64)
        np.add.at(out, vmap, A)
        c = np.bincount(vmap, minlength=nf).astype(np.float64)
        c[c == 0] = 1
        return out / c[:, None]
    clips2 = [(name, dur, [(aggregate(Pf), aggregate(colf))
                            for Pf, colf in frames])
              for name, dur, frames in clips]
    return V2, C2, T2, clips2

def stripify(T, max_seg=165):
    """Strips gulosos bidirecionais por aresta compartilhada,
    semente = tri com menos vizinhos livres. Retorna
    (indices, adc, seg_lens): segmentos <= max_seg vertices,
    primeiros 2 com adc=1 (restart), padding adc p/ multiplo
    de 3. Winding nao importa: GS/VU1 nao fazem backface
    culling e a cor e por vertice (sem normal de face)."""
    from collections import defaultdict, deque
    edge_tris = defaultdict(list)
    for ti, t in enumerate(T):
        for a, b in ((t[0],t[1]), (t[1],t[2]), (t[2],t[0])):
            edge_tris[(min(a,b), max(a,b))].append(ti)
    def free_neighbors(ti):
        t = T[ti]; c = 0
        for a, b in ((t[0],t[1]), (t[1],t[2]), (t[2],t[0])):
            for tj in edge_tris[(min(a,b), max(a,b))]:
                if tj != ti and not used[tj]:
                    c += 1
        return c
    used = np.zeros(len(T), dtype=bool)
    idx, adc, segs = [], [], []
    remaining = len(T)
    while remaining > 0:
        # semente: tri livre com menos vizinhos livres
        seed = min((ti for ti in range(len(T)) if not used[ti]),
                   key=free_neighbors)
        used[seed] = True; remaining -= 1
        strip = deque([int(T[seed][0]), int(T[seed][1]),
                       int(T[seed][2])])
        grew = True
        while grew and len(strip) < max_seg:
            grew = False
            for head in (False, True):
                if len(strip) >= max_seg:
                    break
                a, b = (strip[1], strip[0]) if head else (strip[-2], strip[-1])
                cand = None
                for ti in edge_tris[(min(a,b), max(a,b))]:
                    if not used[ti]:
                        if cand is None or free_neighbors(ti) < free_neighbors(cand):
                            cand = ti
                if cand is None:
                    continue
                third = [int(v) for v in T[cand] if v != a and v != b]
                if len(third) != 1:
                    continue
                used[cand] = True; remaining -= 1; grew = True
                if head:
                    strip.appendleft(third[0])
                else:
                    strip.append(third[0])
        strip = list(strip)
        pad = (-len(strip)) % 3
        idx.extend(strip + [strip[-1]] * pad)
        adc.extend([1, 1] + [0] * (len(strip) - 2) + [1] * pad)
        segs.append(len(strip) + pad)
    return idx, adc, segs

def main():
    g, buf = load_glb(sys.argv[1])
    tex = np.asarray(Image.open(sys.argv[2]).convert('RGB')).astype(np.float64)
    th, tw = tex.shape[:2]
    joints = g['skins'][0]['joints']
    ibm = accessor(g, buf, g['skins'][0]['inverseBindMatrices'])
    ibm = [ibm[i].reshape(4,4).T for i in range(len(joints))]  # col-major
    parent = {}
    for i, n in enumerate(g['nodes']):
        for c in n.get('children', []): parent[c] = i
    # malhas skinned (corpo), na ordem dos nos
    verts, norms, uvs, jidx, jw, tris = [], [], [], [], [], []
    base = 0
    for n in g['nodes']:
        if 'mesh' not in n or 'skin' not in n: continue
        for pr in g['meshes'][n['mesh']]['primitives']:
            at = pr['attributes']
            pos = accessor(g, buf, at['POSITION']).astype(np.float64)
            verts.append(pos)
            norms.append(accessor(g, buf, at['NORMAL']).astype(np.float64))
            uvs.append(accessor(g, buf, at['TEXCOORD_0']).astype(np.float64))
            jidx.append(accessor(g, buf, at['JOINTS_0']).astype(np.int64))
            jw.append(accessor(g, buf, at['WEIGHTS_0']).astype(np.float64))
            idx = accessor(g, buf, pr['indices']).reshape(-1).astype(np.int64)
            tris.append(idx.reshape(-1,3) + base)
            base += len(pos)
    V = np.vstack(verts); N = np.vstack(norms); UV = np.vstack(uvs)
    J = np.vstack(jidx); W = np.vstack(jw); T = np.vstack(tris)
    W = W / np.maximum(W.sum(1, keepdims=True), 1e-6)
    # cor base da textura (paleta KayKit)
    px = np.clip((UV[:,0]%1.0)*(tw-1), 0, tw-1).astype(int)
    py = np.clip((UV[:,1]%1.0)*(th-1), 0, th-1).astype(int)
    base_col = tex[py, px]
    print(f"verts={len(V)} tris={len(T)} joints={len(joints)}")
    print("bbox min", V.min(0), "max", V.max(0))

    clips = []
    for name in CLIPS:
        anim = next(a for a in g['animations'] if a['name'] == name)
        chans = {}
        dur = 0.0
        for ch in anim['channels']:
            smp = anim['samplers'][ch['sampler']]
            times = accessor(g, buf, smp['input']).reshape(-1).astype(np.float64)
            vals = accessor(g, buf, smp['output']).astype(np.float64)
            chans[(ch['target']['node'], ch['target']['path'])] = (times, vals)
            dur = max(dur, float(times[-1]))
        nframes = max(2, int(round(dur*FPS)))
        frames = []
        for fi in range(nframes):
            t = dur * fi / nframes
            local = {}
            for i, n in enumerate(g['nodes']):
                tr = n.get('translation', [0,0,0])
                ro = n.get('rotation', [0,0,0,1])
                sc = n.get('scale', [1,1,1])
                if (i,'translation') in chans:
                    tr = sample(*chans[(i,'translation')], t, False)
                if (i,'rotation') in chans:
                    ro = sample(*chans[(i,'rotation')], t, True)
                if (i,'scale') in chans:
                    sc = sample(*chans[(i,'scale')], t, False)
                local[i] = trs(np.array(tr,float), np.array(ro,float),
                               np.array(sc,float))
            world = {}
            def wmat(i):
                if i not in world:
                    world[i] = (wmat(parent[i]) @ local[i]
                                if i in parent else local[i])
                return world[i]
            skin = [wmat(joints[k]) @ ibm[k] for k in range(len(joints))]
            P = np.zeros_like(V); NN = np.zeros_like(N)
            Vh = np.hstack([V, np.ones((len(V),1))])
            for k in range(4):
                jk = J[:,k]; wk = W[:,k]
                for j in np.unique(jk[wk > 0.001]):
                    sel = (jk == j) & (wk > 0.001)
                    P[sel] += wk[sel,None] * (Vh[sel] @ skin[j].T)[:,:3]
                    NN[sel] += wk[sel,None] * (N[sel] @ skin[j][:3,:3].T)
            nl = np.linalg.norm(NN, axis=1, keepdims=True)
            NN = NN / np.maximum(nl, 1e-6)
            # shade assado: sol quente + ambiente hemisferico
            sun = np.array([0.55, 0.75, 0.35]); sun /= np.linalg.norm(sun)
            diff = np.clip(NN @ sun, 0, 1)
            amb = 0.45 + 0.25*np.clip(NN[:,1], -1, 1)
            col = np.clip(base_col * (amb[:,None] + 0.75*diff[:,None]), 0, 255)
            frames.append((P, col))
        clips.append((name, dur, frames))
        print(name, f"dur={dur:.2f} frames={nframes}",
              "y", min(f[0][:,1].min() for f in frames),
              max(f[0][:,1].max() for f in frames))
    # escala p/ ~1.8m: bbox bind
    height = float(V[:,1].max() - V[:,1].min())
    scale = 1.8 / height if height > 0 else 1.0
    print("height", height, "scale", scale)
    # decimacao opcional: alvo de triangulos (0 = malha original)
    target_tris = int(sys.argv[4]) if len(sys.argv) > 4 else 0
    tris_before, verts_before = len(T), len(V)
    if target_tris > 0:
        V, base_col, T, clips = decimate_collapse(
            V, base_col, T, clips, scale, target_tris)
        print(f"decimate alvo={target_tris} verts {verts_before}->{len(V)}"
              f" tris {tris_before}->{len(T)}")
    strip_idx, strip_adc, strip_segs = stripify(T)
    print(f"stripify verts={len(strip_idx)} segs={len(strip_segs)}"
          f" vert/tri={len(strip_idx)/max(len(T),1):.2f}"
          f" (lista seria {len(T)*3})")
    out = open(sys.argv[3], 'w')
    out.write("/* Gerado por tools/glb_bake.py de asset CC0 KayKit\n"
              " * Adventurers (Rogue), Kay Lousberg, CC0 1.0.\n"
              " * Frames assados 15fps, pos int16 mm, cor RGB. */\n")
    out.write(f"#define ROGUE_VERTS {len(V)}\n#define ROGUE_TRIS {len(T)}\n")
    out.write(f"#define ROGUE_STRIP_VERTS {len(strip_idx)}\n"
              f"#define ROGUE_STRIP_SEGS {len(strip_segs)}\n")
    out.write("static const unsigned short rogue_tris[ROGUE_TRIS][3] = {\n")
    for t in T:
        out.write("{%d,%d,%d}," % tuple(t))
    out.write("\n};\n")
    out.write("static const unsigned short rogue_strip_idx"
              "[ROGUE_STRIP_VERTS] = {\n")
    out.write(",".join(str(i) for i in strip_idx))
    out.write("\n};\n")
    out.write("static const unsigned char rogue_strip_adc"
              "[ROGUE_STRIP_VERTS] = {\n")
    out.write(",".join(str(i) for i in strip_adc))
    out.write("\n};\n")
    out.write("static const unsigned short rogue_strip_segs"
              "[ROGUE_STRIP_SEGS] = {\n")
    out.write(",".join(str(i) for i in strip_segs))
    out.write("\n};\n")
    total = 0
    for ci, (name, dur, frames) in enumerate(clips):
        out.write(f"static const short rogue_clip{ci}_pos"
                  f"[{len(frames)}][ROGUE_VERTS][3] = {{\n")
        for P, col in frames:
            q = np.clip(np.round(P*scale*1000), -32767, 32767).astype(int)
            out.write("{" + ",".join("{%d,%d,%d}" % tuple(r) for r in q) + "},\n")
        out.write("};\n")
        out.write(f"static const unsigned char rogue_clip{ci}_col"
                  f"[{len(frames)}][ROGUE_VERTS][3] = {{\n")
        for P, col in frames:
            c = np.clip(np.round(col), 0, 255).astype(int)
            out.write("{" + ",".join("{%d,%d,%d}" % tuple(r) for r in c) + "},\n")
        out.write("};\n")
        total += len(frames)
    out.write("typedef struct { const short *pos; const unsigned char *col;"
              " int frames; float dur; } rogue_clip_t;\n")
    out.write("static const rogue_clip_t rogue_clips[5] = {\n")
    for ci, (name, dur, frames) in enumerate(clips):
        out.write("{(const short *)rogue_clip%d_pos,"
                  "(const unsigned char *)rogue_clip%d_col,%d,%.3ff},"
                  " /* %s */\n" % (ci, ci, len(frames), dur, name))
    out.write("};\n")
    out.close()
    print("total frames", total, "bytes aprox",
          total*len(V)*9 + len(T)*6)

if __name__ == '__main__':
    main()
