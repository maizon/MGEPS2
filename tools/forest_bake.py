#!/usr/bin/env python3
"""Low Poly Forest FBX -> forest_baked.h (MGEPS2).

Mapa enviado pelo Maicon (FBX binario 7400, 269 modelos
instanciando 10 geometrias, 17 materiais de cor chapada).
Assa offline p/ PS2: escala 0,1 (mundo ~94x96 m, arvore ~5,8 m,
casa ~9x9x7,4 m), decimacao por clustering de vertices com
cor de material preservada por face, normais flat (estilo
low-poly), celulas espaciais p/ culling, instancias de
arvore/pinheiro com 2 LODs e grade de altura do chao p/
colisao do boneco/carro. Runtime nao parseia FBX.

Uso: forest_bake.py <mapa.fbx> <saida.h>
"""
import math
import struct
import sys
import zlib
from collections import defaultdict

SCALE = 0.1


def parse_fbx(path):
    data = open(path, 'rb').read()
    assert data[:21] == b'Kaydara FBX Binary  \x00', 'FBX binario esperado'
    pos = [27]

    def read_node():
        end, num, _plen = struct.unpack('<III', data[pos[0]:pos[0] + 12])
        pos[0] += 12
        if end == 0:
            return None
        nlen = data[pos[0]]
        pos[0] += 1
        name = data[pos[0]:pos[0] + nlen].decode('utf-8', 'replace')
        pos[0] += nlen
        props = []
        for _ in range(num):
            t = chr(data[pos[0]])
            pos[0] += 1
            if t == 'Y':
                v = struct.unpack('<h', data[pos[0]:pos[0] + 2])[0]
                pos[0] += 2
            elif t == 'C':
                v = bool(data[pos[0]])
                pos[0] += 1
            elif t == 'I':
                v = struct.unpack('<i', data[pos[0]:pos[0] + 4])[0]
                pos[0] += 4
            elif t == 'F':
                v = struct.unpack('<f', data[pos[0]:pos[0] + 4])[0]
                pos[0] += 4
            elif t == 'D':
                v = struct.unpack('<d', data[pos[0]:pos[0] + 8])[0]
                pos[0] += 8
            elif t == 'L':
                v = struct.unpack('<q', data[pos[0]:pos[0] + 8])[0]
                pos[0] += 8
            elif t in 'SR':
                ln = struct.unpack('<I', data[pos[0]:pos[0] + 4])[0]
                pos[0] += 4
                raw = data[pos[0]:pos[0] + ln]
                pos[0] += ln
                v = raw.decode('utf-8', 'replace') if t == 'S' else raw
            elif t in 'fdilb':
                ln, enc, clen = struct.unpack(
                    '<III', data[pos[0]:pos[0] + 12])
                pos[0] += 12
                raw = data[pos[0]:pos[0] + clen]
                pos[0] += clen
                if enc == 1:
                    raw = zlib.decompress(raw)
                fmt = {'f': 'f', 'd': 'd', 'i': 'i', 'l': 'q', 'b': 'b'}[t]
                v = list(struct.unpack('<%d%s' % (ln, fmt),
                                       raw[:ln * struct.calcsize(fmt)]))
            else:
                raise ValueError('prop FBX desconhecido: ' + t)
            props.append(v)
        children = []
        while pos[0] < end:
            if data[pos[0]:pos[0] + 13] == b'\x00' * 13:
                pos[0] += 13
                break
            c = read_node()
            if c is None:
                break
            children.append(c)
        pos[0] = end
        return (name, props, children)

    roots = []
    while pos[0] < len(data) - 13:
        n = read_node()
        if n is None:
            break
        roots.append(n)
    return roots


def child(node, name):
    for c in node[2]:
        if c[0] == name:
            return c
    return None


def props70(node):
    d = {}
    p = child(node, 'Properties70')
    if p:
        for c in p[2]:
            if c[0] == 'P' and len(c[1]) >= 4:
                d[c[1][0]] = c[1][4:]
    return d


def rot_xyz(v, deg):
    """FBX Euler XYZ: R = Rz * Ry * Rx (X aplicado primeiro)."""
    x, y, z = v
    ax, ay, az = (math.radians(a) for a in deg)
    y, z = y * math.cos(ax) - z * math.sin(ax), \
        y * math.sin(ax) + z * math.cos(ax)
    x, z = x * math.cos(ay) + z * math.sin(ay), \
        -x * math.sin(ay) + z * math.cos(ay)
    x, y = x * math.cos(az) - y * math.sin(az), \
        x * math.sin(az) + y * math.cos(az)
    return (x, y, z)


def srgb(c):
    """DiffuseColor do FBX e linear; tela espera sRGB."""
    return tuple(max(0, min(255, round(255 * (v ** (1 / 2.2)))))
                 for v in c)


def decimate(tris, target):
    """Clustering de vertices: celula cresce ate caber no alvo.
    Cor entra na chave: fronteira de material nao mistura."""
    if len(tris) <= target:
        return tris
    lo, hi = 0.001, 4.0
    best = tris
    for _ in range(28):
        cell = (lo + hi) / 2
        clusters = {}
        out = []
        for tri, col in tris:
            keys = []
            for p in tri:
                k = (round(p[0] / cell), round(p[1] / cell),
                     round(p[2] / cell), col)
                if k not in clusters:
                    clusters[k] = [0.0, 0.0, 0.0, 0]
                a = clusters[k]
                a[0] += p[0]
                a[1] += p[1]
                a[2] += p[2]
                a[3] += 1
                keys.append(k)
            out.append((keys, col))
        res = []
        for keys, col in out:
            pts = []
            for k in keys:
                a = clusters[k]
                pts.append((a[0] / a[3], a[1] / a[3], a[2] / a[3]))
            if pts[0] == pts[1] or pts[1] == pts[2] or pts[0] == pts[2]:
                continue
            ux, uy, uz = (pts[1][i] - pts[0][i] for i in range(3))
            vx, vy, vz = (pts[2][i] - pts[0][i] for i in range(3))
            cx, cy, cz = uy * vz - uz * vy, uz * vx - ux * vz, \
                ux * vy - uy * vx
            if cx * cx + cy * cy + cz * cz < 1e-8:
                continue
            res.append((tuple(pts), col))
        best = res
        if len(res) > target:
            lo = cell
        else:
            hi = cell
    return best


def main():
    fbx, out_path = sys.argv[1], sys.argv[2]
    roots = parse_fbx(fbx)
    objs = {}
    children_of = defaultdict(list)
    for r in roots:
        if r[0] == 'Objects':
            for c in r[2]:
                objs[c[1][0]] = c
        if r[0] == 'Connections':
            for c in r[2]:
                if c[1][0] in ('OO', 'OP'):
                    children_of[c[1][2]].append(c[1][1])
    geoms = {i: o for i, o in objs.items() if o[0] == 'Geometry'}
    models = {i: o for i, o in objs.items() if o[0] == 'Model'}
    mats = {i: o for i, o in objs.items() if o[0] == 'Material'}
    mat_color = {i: srgb(props70(o)['DiffuseColor'][:3])
                 for i, o in mats.items()}

    def geom_tris(gid, mat_ids):
        """Triangulos locais (pos, cor) da geometria."""
        g = geoms[gid]
        v = child(g, 'Vertices')[1][0]
        verts = [(v[i], v[i + 1], v[i + 2])
                 for i in range(0, len(v), 3)]
        idx = child(g, 'PolygonVertexIndex')[1][0]
        polys, cur = [], []
        for x in idx:
            if x < 0:
                cur.append(~x)
                polys.append(cur)
                cur = []
            else:
                cur.append(x)
        lem = child(g, 'LayerElementMaterial')
        mapping = child(lem, 'MappingInformationType')[1][0]
        midx = child(lem, 'Materials')[1][0]
        tris = []
        for pi, poly in enumerate(polys):
            slot = midx[0] if mapping == 'AllSame' else midx[pi]
            col = mat_color[mat_ids[slot]]
            for k in range(1, len(poly) - 1):
                tris.append(((verts[poly[0]], verts[poly[k]],
                              verts[poly[k + 1]]), col))
        return tris

    def model_parts(m):
        gid = None
        mat_ids = []
        for cid in children_of[m[1][0]]:
            if cid in geoms:
                gid = cid
            elif cid in mats:
                mat_ids.append(cid)
        return gid, mat_ids

    def world_tris(m):
        p = props70(m)
        t = p.get('Lcl Translation', [0, 0, 0])
        r = p.get('Lcl Rotation', [0, 0, 0])
        s = p.get('Lcl Scaling', [1, 1, 1])
        gid, mat_ids = model_parts(m)
        out = []
        for tri, col in geom_tris(gid, mat_ids):
            pts = []
            for v in tri:
                w = rot_xyz((v[0] * s[0], v[1] * s[1], v[2] * s[2]), r)
                pts.append(tuple((w[i] + t[i]) * SCALE for i in range(3)))
            out.append((tuple(pts), col))
        return out

    static = []          # (tri, cor) mundo
    ground_tris = []
    instances = []       # (tipo, x, y, z, yaw_rad, escala)
    local = {}           # tipo -> tris locais assados (sem yaw/pos)
    targets = {'Ground': 2400, 'Lake': 400, 'House': 1800,
               'Well': 700, 'Barrel': 130}
    for m in models.values():
        name = m[1][1].split('\x00')[0]
        base = name.split('.')[0]
        if m[1][2] != 'Mesh':
            continue
        if base in ('tree', 'pine'):
            p = props70(m)
            t = p.get('Lcl Translation', [0, 0, 0])
            r = p.get('Lcl Rotation', [0, 0, 0])
            s = p.get('Lcl Scaling', [1, 1, 1])[0]
            instances.append((base, t[0] * SCALE, t[1] * SCALE,
                              t[2] * SCALE, math.radians(r[1]), s))
            if base not in local:
                gid, mat_ids = model_parts(m)
                # local: Rx(-90) poe Z-up de pe; arvore ja com a
                # escala fixa dela, pinheiro unitario (escala por
                # instancia no runtime).
                unit = s if base == 'tree' else 1.0
                tris = []
                for tri, col in geom_tris(gid, mat_ids):
                    pts = []
                    for v in tri:
                        w = rot_xyz((v[0] * unit, v[1] * unit,
                                     v[2] * unit), (-90, 0, 0))
                        pts.append(tuple(w[i] * SCALE for i in range(3)))
                    tris.append((tuple(pts), col))
                local[base] = tris
        else:
            tris = world_tris(m)
            if base == 'Ground':
                ground_tris = tris
            static.extend(decimate(tris, targets.get(base, 800)))
            print(base, len(tris), '->', 'static total', len(static))

    def decimate_by_color(tris, target, min_per_color):
        """Decima por material com cota minima por cor.

        O clustering global apagava o tronco fino no LOD1
        (tree 74 tris so de copa, pine 46 sem tronco): arvore
        de fundo virava lasca verde flutuante, pior com VU
        porque o fundo e emitido por ultimo. Cada cor mantem
        pelo menos min_per_color tris (ou o total dela)."""
        by_color = defaultdict(list)
        for tri, col in tris:
            by_color[col].append((tri, col))
        # Copa (verde dominante) pesa 3x: o tronco tem mais
        # tris na origem, mas quem le na tela e a copa; sem
        # peso o LOD vira tronco detalhado com copa lascada.
        def weight(col, group):
            w = 3.0 if col[1] > col[0] and col[1] > col[2] else 1.0
            return w * math.sqrt(len(group))
        total_w = sum(weight(c, g) for c, g in by_color.items())
        out = []
        for col, group in sorted(by_color.items()):
            quota = max(min_per_color,
                        round(target * weight(col, group) / total_w))
            out.extend(decimate(group, min(quota, len(group))))
        return out

    lod = {}
    for base, (t0, t1) in {'tree': (300, 96),
                           'pine': (140, 64)}.items():
        # tree LOD0 global ja le bem (per-color quebrava o
        # tronco em render offline); pinheiro LOD0 per-color
        # recupera o tronco (6 tris soltos no global).
        lod[(base, 0)] = (decimate(local[base], t0) if base == 'tree'
                          else decimate_by_color(local[base], t0, 36))
        lod[(base, 1)] = decimate_by_color(local[base], t1, 24)
        print(base, 'orig', len(local[base]), 'lod0',
              len(lod[(base, 0)]), 'lod1', len(lod[(base, 1)]))
    print('instances', len(instances), 'static tris', len(static))

    # Grade de altura do chao (97x97, passo 1 m, -48..48):
    # maior Y baricentrico dos triangulos do Ground no ponto.
    N = 97
    height = [[None] * N for _ in range(N)]
    for tri, _col in ground_tris:
        (ax, ay, az), (bx, by, bz), (cx, cy, cz) = tri
        den = (bz - cz) * (ax - cx) + (cx - bx) * (az - cz)
        if abs(den) < 1e-9:
            continue
        x0 = max(0, int(math.floor(min(ax, bx, cx))) + 48)
        x1 = min(N - 1, int(math.ceil(max(ax, bx, cx))) + 48)
        z0 = max(0, int(math.floor(min(az, bz, cz))) + 48)
        z1 = min(N - 1, int(math.ceil(max(az, bz, cz))) + 48)
        for gz in range(z0, z1 + 1):
            for gx in range(x0, x1 + 1):
                px, pz = gx - 48.0, gz - 48.0
                w0 = ((bz - cz) * (px - cx) +
                      (cx - bx) * (pz - cz)) / den
                w1 = ((cz - az) * (px - cx) +
                      (ax - cx) * (pz - cz)) / den
                w2 = 1 - w0 - w1
                if w0 < -0.01 or w1 < -0.01 or w2 < -0.01:
                    continue
                y = w0 * ay + w1 * by + w2 * cy
                if height[gz][gx] is None or y > height[gz][gx]:
                    height[gz][gx] = y
    for _ in range(60):
        missing = [(x, z) for z in range(N) for x in range(N)
                   if height[z][x] is None]
        if not missing:
            break
        for x, z in missing:
            vals = [height[z + dz][x + dx]
                    for dx, dz in ((1, 0), (-1, 0), (0, 1), (0, -1))
                    if 0 <= x + dx < N and 0 <= z + dz < N
                    and height[z + dz][x + dx] is not None]
            if vals:
                height[z][x] = sum(vals) / len(vals)

    # Celulas espaciais do estatico: 8x8 de 12 m.
    cells = defaultdict(list)
    for tri, col in static:
        cx = sum(p[0] for p in tri) / 3
        cz = sum(p[2] for p in tri) / 3
        gx = max(0, min(7, int((cx + 48) // 12)))
        gz = max(0, min(7, int((cz + 48) // 12)))
        cells[(gz, gx)].append((tri, col))
    ordered = []
    cell_ranges = []
    for gz in range(8):
        for gx in range(8):
            cell_ranges.append((len(ordered),
                                len(cells.get((gz, gx), []))))
            ordered.extend(cells.get((gz, gx), []))

    def tri_arrays(tris, pos_scale):
        pos, nor, col = [], [], []
        for tri, c in tris:
            ux, uy, uz = (tri[1][i] - tri[0][i] for i in range(3))
            vx, vy, vz = (tri[2][i] - tri[0][i] for i in range(3))
            nx, ny, nz = uy * vz - uz * vy, uz * vx - ux * vz, \
                ux * vy - uy * vx
            ln = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
            nor.append(tuple(round(127 * n / ln)
                             for n in (nx, ny, nz)))
            col.append(c)
            for p in tri:
                pos.append(tuple(round(v * pos_scale) for v in p))
        return pos, nor, col

    def emit_array(f, decl, rows, per_line=6):
        f.write(decl + ' = {\n')
        for i in range(0, len(rows), per_line):
            f.write(','.join('{' + ','.join(str(v) for v in r) + '}'
                             for r in rows[i:i + per_line]) + ',\n')
        f.write('};\n')

    with open(out_path, 'w') as f:
        f.write('/* GERADO por tools/forest_bake.py -- nao editar.\n'
                ' * Low Poly Forest (FBX do Maicon) assado p/ PS2:\n'
                ' * escala 0,1, decimado c/ cor de material por face,\n'
                ' * normal flat, celulas 12 m, instancias c/ 2 LODs. */\n')
        pos, nor, col = tri_arrays(ordered, 100)  # cm
        f.write('#define FOREST_STATIC_TRIS %d\n' % len(ordered))
        emit_array(f, 'static const short forest_static_pos'
                      '[FOREST_STATIC_TRIS * 3][3]', pos)
        emit_array(f, 'static const signed char forest_static_nor'
                      '[FOREST_STATIC_TRIS][3]', nor)
        emit_array(f, 'static const unsigned char forest_static_col'
                      '[FOREST_STATIC_TRIS][3]', col)
        emit_array(f, 'static const unsigned short forest_cell_range'
                      '[64][2]', cell_ranges)
        for base in ('tree', 'pine'):
            for lv in (0, 1):
                tris = lod[(base, lv)]
                pos, nor, col = tri_arrays(tris, 1000)  # mm
                nm = 'FOREST_%s_LOD%d_TRIS' % (base.upper(), lv)
                f.write('#define %s %d\n' % (nm, len(tris)))
                emit_array(f, 'static const short forest_%s_lod%d_pos'
                              '[%s * 3][3]' % (base, lv, nm), pos)
                emit_array(f, 'static const signed char '
                              'forest_%s_lod%d_nor[%s][3]'
                              % (base, lv, nm), nor)
                emit_array(f, 'static const unsigned char '
                              'forest_%s_lod%d_col[%s][3]'
                              % (base, lv, nm), col)
        f.write('#define FOREST_INSTANCES %d\n' % len(instances))
        rows = [(0 if b == 'tree' else 1, round(x * 100),
                 round(y * 100), round(z * 100),
                 round(math.degrees(yaw) * 10) % 3600,
                 round(s * 1000))
                for b, x, y, z, yaw, s in instances]
        emit_array(f, 'static const short forest_inst'
                      '[FOREST_INSTANCES][6]', rows)
        f.write('/* altura do chao cm, grade 97x97 passo 1 m '
                '(-48..48) */\n')
        emit_array(f, 'static const short forest_height[97][97]',
                   [tuple(round(height[z][x] * 100) for x in range(N))
                    for z in range(N)], per_line=1)
    print('wrote', out_path)


if __name__ == '__main__':
    main()
