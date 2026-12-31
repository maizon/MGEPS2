#!/usr/bin/env python3
"""Pipeline de mapa real do MGEPS2: OpenStreetMap + DEM -> header C assado.

Separacao de responsabilidades (arquitetura modular):
  - PIPELINE (este arquivo, roda no PC): le geografia real, projeta,
    simplifica, classifica materiais/alturas e assa arrays quantizados.
  - ASSETS (assets/realmap/): JSON OSM (ODbL) + DEM SRTM + atribuicao.
  - DEMO (src/platform/ps2/realmap_demo.h): consome o header assado.
  - ENGINE (main.c + src/): nao sabe de OSM; so emite triangulos VU1.

Uso:
  osm_map_bake.py mapa_osm.json dem.json saida.h [--obj saida.obj]
                  [--center LAT LON] [--size METROS]

Entrada OSM: JSON do Overpass com `out geom;` (ways com geometry).
Entrada DEM: JSON do OpenTopoData (results[].elevation em grade
regular, ordem linha a linha de sul p/ norte) ou {"grid":[[...]]}.
Sem DEM: terreno plano (altura 0) -- nunca inventa relevo.

Saida: arrays int16 em decimetros (posicao) e centimetros (altura),
predios extrudados com telhado, ruas como polilinhas com largura por
classe, pracas/parques, grade de terreno com normais implicitas no
runtime. Estatisticas impressas e gravadas no cabecalho do header.
"""
import json, math, sys, hashlib

ROAD_W = {"motorway": 14, "trunk": 12, "primary": 11, "secondary": 10,
          "tertiary": 9, "residential": 7.5, "unclassified": 7,
          "service": 5, "pedestrian": 6, "footway": 2.5, "path": 2,
          "cycleway": 2.5, "living_street": 6, "track": 3.5}
ROAD_CLASS = {"motorway": 3, "trunk": 3, "primary": 3, "secondary": 2,
              "tertiary": 2, "residential": 1, "unclassified": 1,
              "service": 0, "pedestrian": 0, "footway": 0, "path": 0}


def project(lat, lon, clat, clon):
    """Lat/lon -> metros locais: x=leste, z=sul (norte = -z)."""
    x = (lon - clon) * 111320.0 * math.cos(math.radians(clat))
    z = -(lat - clat) * 110540.0
    return x, z


def simplify(pts, tol):
    """Douglas-Peucker iterativo (preserva silhueta, corta ruido)."""
    if len(pts) <= 2:
        return pts
    keep = [False] * len(pts)
    keep[0] = keep[-1] = True
    stack = [(0, len(pts) - 1)]
    while stack:
        a, b = stack.pop()
        ax, az = pts[a]; bx, bz = pts[b]
        dx, dz = bx - ax, bz - az
        ln = math.hypot(dx, dz) or 1e-9
        worst, wi = tol, -1
        for i in range(a + 1, b):
            px, pz = pts[i]
            d = abs((px - ax) * dz - (pz - az) * dx) / ln
            if d > worst:
                worst, wi = d, i
        if wi >= 0:
            keep[wi] = True
            stack.append((a, wi)); stack.append((wi, b))
    return [p for p, k in zip(pts, keep) if k]


def simplify_closed(pts, tol):
    """RDP p/ poligono fechado: ancora no ponto mais distante do
    primeiro e simplifica as duas cadeias (senao a reta degenera)."""
    if len(pts) <= 4:
        return pts
    far = max(range(len(pts)),
              key=lambda i: (pts[i][0]-pts[0][0])**2
              + (pts[i][1]-pts[0][1])**2)
    a = simplify(pts[:far + 1], tol)
    b = simplify(pts[far:] + [pts[0]], tol)
    return a[:-1] + b[:-1]


def poly_area(pts):
    a = 0.0
    for i in range(len(pts)):
        x0, z0 = pts[i]; x1, z1 = pts[(i + 1) % len(pts)]
        a += x0 * z1 - x1 * z0
    return a * 0.5


def centroid(pts):
    return (sum(p[0] for p in pts) / len(pts),
            sum(p[1] for p in pts) / len(pts))


def hash01(seed):
    h = hashlib.md5(str(seed).encode()).digest()
    return int.from_bytes(h[:4], "little") / 4294967295.0


def load_dem(path, n=25):
    """Grade n x n de alturas (m, relativa ao minimo), sul->norte."""
    if not path:
        return [[0.0] * n for _ in range(n)], 0.0, 0.0
    d = json.load(open(path))
    if "grid" in d:
        g = d["grid"]
    else:
        vals = [r["elevation"] for r in d["results"]
                if r.get("elevation") is not None]
        side = int(round(math.sqrt(len(vals))))
        g = [vals[i * side:(i + 1) * side] for i in range(side)]
    lo = min(min(r) for r in g); hi = max(max(r) for r in g)
    # reamostra bilinear p/ n x n e suaviza (SRTM 90m e ruidoso)
    out = []
    for i in range(n):
        row = []
        for j in range(n):
            fi = i * (len(g) - 1) / (n - 1)
            fj = j * (len(g[0]) - 1) / (n - 1)
            i0, j0 = int(fi), int(fj)
            i1 = min(i0 + 1, len(g) - 1); j1 = min(j0 + 1, len(g[0]) - 1)
            ti, tj = fi - i0, fj - j0
            v = (g[i0][j0] * (1 - ti) * (1 - tj) + g[i1][j0] * ti * (1 - tj)
                 + g[i0][j1] * (1 - ti) * tj + g[i1][j1] * ti * tj)
            row.append(v - lo)
        out.append(row)
    for _ in range(2):  # suavizacao leve, preserva relevo real
        out = [[(out[i][j] * 2 + out[max(i-1,0)][j] + out[min(i+1,n-1)][j]
                 + out[i][max(j-1,0)] + out[i][min(j+1,n-1)]) / 6.0
                for j in range(n)] for i in range(n)]
    return out, lo, hi


def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    osm_path, dem_path, out_path = args[0], args[1], args[2]
    obj_path = None
    center = None
    size = 240.0
    it = iter(sys.argv[1:])
    for a in it:
        if a == "--obj": obj_path = next(it)
        elif a == "--center": center = (float(next(it)), float(next(it)))
        elif a == "--size": size = float(next(it))
    osm = json.load(open(osm_path))
    els = [e for e in osm["elements"] if e.get("geometry")]
    if center is None:
        lats = [p["lat"] for e in els for p in e["geometry"]]
        lons = [p["lon"] for e in els for p in e["geometry"]]
        center = ((min(lats) + max(lats)) / 2, (min(lons) + max(lons)) / 2)
    clat, clon = center
    half = size / 2.0
    terrain, dem_lo, dem_hi = load_dem(dem_path if dem_path != "-" else None)

    buildings, roads, parks = [], [], []
    spawn = None
    for e in els:
        t = e.get("tags", {})
        pts = [project(p["lat"], p["lon"], clat, clon)
               for p in e["geometry"]]
        if "building" in t:
            if len(pts) > 1 and pts[0] == pts[-1]:
                pts = pts[:-1]
            pts = simplify_closed(pts, 0.35)
            if len(pts) < 3 or len(pts) > 24:
                continue
            area = abs(poly_area(pts))
            if area < 12:
                continue
            cx, cz = centroid(pts)
            if abs(cx) > half or abs(cz) > half:
                continue
            levels = t.get("building:levels")
            if levels and str(levels).replace(".", "").isdigit():
                h = float(levels) * 3.1
            elif t.get("height"):
                try: h = float(str(t["height"]).split()[0])
                except ValueError: h = 6.0
            else:  # altura plausivel deterministica (nao e medicao)
                h = 4.5 + hash01(e["id"]) * 9.0
                if area > 600: h += 3.0
            roof = 1 if (area < 220 and hash01(e["id"] + 7) < 0.55) else 0
            buildings.append(dict(pts=pts, h=h, roof=roof,
                                  color=int(hash01(e["id"] + 13) * 8) % 8,
                                  name=t.get("name", "")))
        elif "highway" in t:
            pts = simplify(pts, 0.5)
            pts = [p for p in pts if abs(p[0]) <= half + 20
                   and abs(p[1]) <= half + 20]
            if len(pts) < 2:
                continue
            roads.append(dict(pts=pts,
                              w=ROAD_W.get(t["highway"], 6.0),
                              cls=ROAD_CLASS.get(t["highway"], 1),
                              name=t.get("name", "")))
        elif t.get("leisure") in ("park", "garden", "pitch") or \
                t.get("landuse") in ("grass", "forest", "meadow"):
            if len(pts) > 1 and pts[0] == pts[-1]:
                pts = pts[:-1]
            if len(pts) >= 3:
                parks.append(dict(pts=simplify_closed(pts, 0.6),
                                  name=t.get("name", "")))
                if spawn is None and "Pra" in t.get("name", ""):
                    spawn = centroid(pts)
    if spawn is None:
        spawn = (0.0, 0.0)

    # ---- emite header C quantizado ----
    def dm(v): return int(round(v * 10))
    lines = []
    lines.append("/* GERADO por tools/osm_map_bake.py -- nao editar a mao.")
    lines.append(" * Geografia: OpenStreetMap (ODbL, atribuicao em")
    lines.append(" * assets/realmap/ATTRIBUTION.md) + relevo SRTM.")
    lines.append(f" * Centro {clat:.6f},{clon:.6f} tamanho {size:.0f}m; "
                 f"DEM {dem_lo:.0f}-{dem_hi:.0f}m.")
    lines.append(f" * Predios {len(buildings)} ruas {len(roads)} "
                 f"pracas {len(parks)} spawn {spawn[0]:.1f},{spawn[1]:.1f} */")
    lines.append("#ifndef CRATO_BAKED_H\n#define CRATO_BAKED_H")
    lines.append(f"#define RM_SIZE {size:.1f}f")
    lines.append(f"#define RM_SPAWN_X {spawn[0]:.2f}f")
    lines.append(f"#define RM_SPAWN_Z {spawn[1]:.2f}f")
    n = len(terrain)
    lines.append(f"#define RM_TERRAIN_N {n}")
    flat = ",".join(str(int(round(terrain[n - 1 - i][j] * 100)))
                    for i in range(n) for j in range(n))
    lines.append("/* altura cm, linha 0 = norte (-z), col 0 = oeste */")
    lines.append(f"static const short rm_terrain[{n*n}] = {{{flat}}};")

    def emit_polys(name, items, extra_fn):
        pts_all, meta = [], []
        for it_ in items:
            off = len(pts_all)
            pts_all.extend(it_["pts"])
            meta.append((off, len(it_["pts"])) + extra_fn(it_))
        flat = ",".join(f"{dm(x)},{dm(z)}" for x, z in pts_all)
        lines.append(f"#define RM_{name}_COUNT {len(items)}")
        lines.append(f"static const short rm_{name.lower()}_pts"
                     f"[{max(len(pts_all)*2,2)}] = {{{flat or '0,0'}}};")
        return meta

    meta = emit_polys("BUILDING", buildings,
                      lambda b: (int(b["h"] * 100), b["roof"], b["color"]))
    lines.append("/* off,count,altura_cm,telhado(0 laje/1 duas aguas),cor */")
    lines.append("static const short rm_building_meta[%d][5] = {%s};"
                 % (max(len(meta), 1),
                    ",".join("{%d,%d,%d,%d,%d}" % m for m in meta) or "{0,0,0,0,0}"))
    meta = emit_polys("ROAD", roads,
                      lambda r: (int(r["w"] * 10), r["cls"]))
    lines.append("/* off,count,largura_dm,classe */")
    lines.append("static const short rm_road_meta[%d][4] = {%s};"
                 % (max(len(meta), 1),
                    ",".join("{%d,%d,%d,%d}" % m for m in meta) or "{0,0,0,0}"))
    meta = emit_polys("PARK", parks, lambda p: ())
    lines.append("static const short rm_park_meta[%d][2] = {%s};"
                 % (max(len(meta), 1),
                    ",".join("{%d,%d}" % m for m in meta) or "{0,0}"))
    names = [b["name"] for b in buildings if b["name"]] + \
            [r["name"] for r in roads if r["name"]]
    lines.append("/* nomes reais no recorte: %s */"
                 % "; ".join(sorted(set(names))[:24]))
    lines.append("#endif")
    open(out_path, "w").write("\n".join(lines) + "\n")

    if obj_path:  # inspecao no PC (Blender etc.), nao vai p/ ISO
        with open(obj_path, "w") as f:
            f.write("# MGEPS2 mapa real (OSM ODbL) - inspecao\n")
            v = 1
            for b in buildings:
                for x, z in b["pts"]:
                    f.write(f"v {x:.2f} 0 {z:.2f}\n")
                for x, z in b["pts"]:
                    f.write(f"v {x:.2f} {b['h']:.2f} {z:.2f}\n")
                m = len(b["pts"])
                for i in range(m):
                    j = (i + 1) % m
                    f.write(f"f {v+i} {v+j} {v+m+j} {v+m+i}\n")
                f.write("f " + " ".join(str(v + m + i)
                                         for i in range(m)) + "\n")
                v += 2 * m
    tris = sum(len(b["pts"]) * 2 + max(len(b["pts"]) - 2, 0)
               for b in buildings)
    print(f"predios={len(buildings)} ruas={len(roads)} pracas={len(parks)} "
          f"tri_predios~{tris} terreno={n}x{n} DEM={dem_lo:.0f}-{dem_hi:.0f}m "
          f"spawn={spawn[0]:.1f},{spawn[1]:.1f} -> {out_path}")


if __name__ == "__main__":
    main()
