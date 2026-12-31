#!/usr/bin/env python3
"""Gera forest_subcells.h: indice dos tris estaticos agrupados
em subcelulas XZ de 4 m com esfera envolvente real por grupo.
Permite skip-guard por subcelula (sem vu0_clip3 por triangulo)
quando a esfera esta inteira no frustum. Fase 2 EE x VU."""
import collections
import math
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parent.parent
SRC = ROOT / "src/platform/ps2/forest_baked.h"
OUT = ROOT / "src/platform/ps2/forest_subcells.h"
SIZE = 4.0
N = int(96 / SIZE)

text = SRC.read_text()
pos = [tuple(map(int, p)) for p in
       re.findall(r"\{(-?\d+),(-?\d+),(-?\d+)\}",
                  text.split("forest_static_nor")[0])]
tris = [pos[i * 3:(i + 1) * 3] for i in range(len(pos) // 3)]

groups = collections.defaultdict(list)
for i, t in enumerate(tris):
    cx = sum(p[0] for p in t) / 300.0
    cz = sum(p[2] for p in t) / 300.0
    gx = min(N - 1, max(0, int((cx + 48) // SIZE)))
    gz = min(N - 1, max(0, int((cz + 48) // SIZE)))
    groups[gz * N + gx].append(i)

order = []
meta = []
for key in sorted(groups):
    idxs = groups[key]
    pts = [p for i in idxs for p in tris[i]]
    center = [sum(p[a] for p in pts) / len(pts) / 100.0 for a in range(3)]
    radius = max(math.dist(center, [p[a] / 100.0 for a in range(3)])
                 for p in pts)
    aabb = [min(p[a] for p in pts) for a in range(3)] + \
           [max(p[a] for p in pts) for a in range(3)]
    # AABB exata em cm: contem todos os vertices por construcao
    # (min/max inteiros, sem arredondamento que encolha).
    for pt in pts:
        assert all(aabb[a] <= pt[a] <= aabb[a + 3] for a in range(3))
    meta.append((len(order), len(idxs), center, radius, aabb))
    order.extend(idxs)

assert len(order) == len(tris) and sorted(order) == list(range(len(tris)))

lines = [
    "/* GERADO por tools/forest_subcells.py -- nao editar.",
    " * Subcelulas XZ 4 m dos tris estaticos + esfera real.",
    " * Fase 2 EE x VU: skip-guard por subcelula. */",
    f"#define FOREST_SUBCELLS {len(meta)}",
    "static const unsigned short forest_sub_index[FOREST_STATIC_TRIS] = {",
]
for i in range(0, len(order), 16):
    lines.append(",".join(str(v) for v in order[i:i + 16]) + ",")
lines += [
    "};",
    "/* start, count, cx, cy, cz, raio (centimetros) */",
    "static const short forest_sub_meta[FOREST_SUBCELLS][6] = {",
]
for start, count, center, radius, aabb in meta:
    lines.append("{%d,%d,%d,%d,%d,%d}," % (
        start, count,
        round(center[0] * 100), round(center[1] * 100),
        round(center[2] * 100), math.ceil(radius * 100)))
lines += [
    "};",
    "/* minx,miny,minz,maxx,maxy,maxz exatos (centimetros) */",
    "static const short forest_sub_aabb[FOREST_SUBCELLS][6] = {",
]
for start, count, center, radius, aabb in meta:
    lines.append("{%d,%d,%d,%d,%d,%d}," % tuple(aabb))
lines.append("};")
OUT.write_text("\n".join(lines) + "\n")
radii = sorted(m[3] for m in meta)
print(f"{len(meta)} subcelulas, raio med {radii[len(radii)//2]:.2f} "
      f"p90 {radii[int(len(radii)*0.9)]:.2f} max {radii[-1]:.2f}")
