#!/usr/bin/env python3
"""Editor inicial de mapa/cidade da MGEPS2 (CLI, somente stdlib).

Gera uma cidade procedural deterministica, sem assets externos, a partir
de seed, largura, profundidade, densidade, altura maxima e ruas. A
saida padrao contem:

  - um chunk .mgck por celula da grade, no formato v1 ja lido pelo C;
  - city_manifest.json deterministico (sem data, hora ou caminho
    absoluto), com configuracao, ruas, predios, chunks, contagens,
    checksum FNV-1a e SHA-256 de cada chunk.

Convencoes de coordenadas (as mesmas do runtime atual):

  - a cidade e centrada na origem: x em [-largura/2, largura/2] e
    z em [-profundidade/2, profundidade/2], em metros;
  - o chunk (cx, cz) cobre [cx*tamanho, (cx+1)*tamanho) em cada eixo;
  - vertices e colisores gravados no .mgck sao LOCAIS ao chunk, isto
    e, mundo - (cx*tamanho, cz*tamanho). O tamanho padrao e 16 m, o
    CHUNK_SIZE atual de src/platform/ps2/main.c;
  - predios que cruzam a borda de um chunk sao recortados em caixas
    menores em cada chunk (geometria e colisor), sem buraco na uniao.

As ruas sao uma grade ortogonal: linhas de centro a cada
--ruas/--rua-espacamento metros, com --rua-largura metros de largura.
Os quarteiroes entre ruas sao divididos em lotes de ~8 m; a densidade
e a probabilidade deterministica de um lote ter predio. A altura de
cada predio varia com a seed e cai um pouco longe do centro, sempre
respeitando --altura-max.

O binario e montado e validado reutilizando tools/chunk_tool.py
(build_chunk_bytes/parse_and_validate), sem alterar esse arquivo.
Cada chunk tambem precisa caber no orcamento padrao do
``chunk_tool.py --budget``; se nao couber, nada e gravado.

Uso:
  python3 tools/city_editor.py build/cidade --seed 7 \\
      --largura 128 --profundidade 128 --densidade 0.65 \\
      --altura-max 36 --ruas 32 --rua-largura 8
  python3 tools/city_editor.py build/cidade --seed 7 --previa
  python3 tools/chunk_tool.py --check build/cidade/chunk_+000_+000.mgck
  python3 tools/chunk_tool.py --budget build/cidade/chunk_+000_+000.mgck

Aliases em ingles (--width, --depth, --density, --max-height,
--street-spacing, --street-width, --format, --force, --preview)
apontam para os mesmos parametros.
"""

import argparse
import hashlib
import importlib.util
import json
import math
import os
import sys
import tempfile
from dataclasses import dataclass
from pathlib import Path


def _load_chunk_tool():
    """Carrega o chunk_tool.py vizinho sem depender do sys.path.

    Assim o editor funciona tanto como script (tools/city_editor.py)
    quanto importado por caminho nos testes, sempre reutilizando o
    formato/funcoes existentes em vez de duplicar o layout binario.
    """
    path = Path(__file__).resolve().with_name("chunk_tool.py")
    spec = importlib.util.spec_from_file_location(
        "_mgeps2_chunk_tool", path)
    if spec is None or spec.loader is None:
        raise ImportError("nao consegui carregar %s" % path)
    module = importlib.util.module_from_spec(spec)
    previous = sys.dont_write_bytecode
    sys.dont_write_bytecode = True  # nao gerar __pycache__ ao importar
    try:
        spec.loader.exec_module(module)
    finally:
        sys.dont_write_bytecode = previous
    return module


chunk_tool = _load_chunk_tool()

MANIFEST_NAME = "city_manifest.json"
MANIFEST_FORMAT = "mgeps2-city"
MANIFEST_VERSION = 1
DEFAULT_CHUNK_SIZE_M = 16.0   # CHUNK_SIZE atual do runtime PS2
TARGET_LOT_M = 8.0            # lado alvo do lote dentro do quarteirao
MIN_LOT_M = 5.0               # quarteirao menor que isso fica vazio
MAX_CHUNKS = 4096
MAX_BUILDINGS = 100000
_EPS = 1e-9


@dataclass(frozen=True)
class CityConfig:
    """Parametros da cidade. Validacao em validate_config()."""

    seed: int = 1
    width_m: float = 128.0
    depth_m: float = 128.0
    density: float = 0.65
    max_height_m: float = 36.0
    street_spacing_m: float = 32.0
    street_width_m: float = 8.0
    chunk_size_m: float = DEFAULT_CHUNK_SIZE_M


@dataclass(frozen=True)
class Street:
    orientation: str          # "vertical" (corre em z) ou "horizontal"
    center_m: float           # x da rua vertical / z da horizontal
    width_m: float
    start_m: float            # inicio ao longo do eixo da rua
    end_m: float
    bounds_m: tuple           # (xmin, zmin, xmax, zmax) no mundo


@dataclass(frozen=True)
class Building:
    building_id: str
    lot_bounds_m: tuple       # (xmin, zmin, xmax, zmax) no mundo
    center_m: tuple           # (x, z) no mundo
    footprint_m: tuple        # (largura x, profundidade z)
    height_m: float
    bounds_m: tuple           # (xmin, zmin, xmax, zmax) no mundo


@dataclass(frozen=True)
class CityPlan:
    config: CityConfig
    bounds_m: tuple           # (xmin, zmin, xmax, zmax) da cidade
    streets: tuple
    buildings: tuple
    lot_count: int
    block_spans_x: tuple      # intervalos x fora das ruas verticais
    block_spans_z: tuple      # intervalos z fora das ruas horizontais


@dataclass(frozen=True)
class ChunkArtifact:
    coord_x: int
    coord_z: int
    file_name: str
    bounds_m: tuple           # retangulo do chunk no mundo
    data: bytes
    info: dict                # retorno de chunk_tool.parse_and_validate
    building_ids: tuple


def _is_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def validate_config(config):
    """Valida a configuracao; levanta ValueError com o motivo."""
    if isinstance(config.seed, bool) or not isinstance(config.seed, int):
        raise ValueError("seed precisa ser um inteiro")
    if not 0 <= config.seed <= 0xFFFFFFFF:
        raise ValueError("seed fora da faixa 0..4294967295: %r"
                         % (config.seed,))
    ranges = (
        ("largura", config.width_m, 8.0, 2048.0),
        ("profundidade", config.depth_m, 8.0, 2048.0),
        ("densidade", config.density, 0.0, 1.0),
        ("altura-max", config.max_height_m, 2.0, 160.0),
        ("ruas (espacamento)", config.street_spacing_m, 12.0, 256.0),
        ("rua-largura", config.street_width_m, 3.0, 20.0),
        ("tamanho-chunk", config.chunk_size_m, 8.0, 64.0),
    )
    for name, value, low, high in ranges:
        if not _is_number(value) or not math.isfinite(value):
            raise ValueError("%s precisa ser um numero finito: %r"
                             % (name, value))
        if not low <= value <= high:
            raise ValueError("%s fora da faixa %s..%s: %r"
                             % (name, low, high, value))
    if config.street_width_m >= min(config.width_m, config.depth_m):
        raise ValueError(
            "rua-largura (%s) precisa ser menor que largura e "
            "profundidade (%s x %s)"
            % (config.street_width_m, config.width_m, config.depth_m))
    if config.street_spacing_m - config.street_width_m < MIN_LOT_M:
        raise ValueError(
            "quarteirao pequeno demais: ruas a cada %s m com %s m de "
            "largura deixam %s m de quarteirao (minimo %s m); aumente "
            "--ruas ou diminua --rua-largura"
            % (config.street_spacing_m, config.street_width_m,
               config.street_spacing_m - config.street_width_m, MIN_LOT_M))
    chunks_x = _chunk_span(config.width_m, config.chunk_size_m)
    chunks_z = _chunk_span(config.depth_m, config.chunk_size_m)
    if chunks_x * chunks_z > MAX_CHUNKS:
        raise ValueError(
            "cidade geraria %d chunks (%d x %d), acima do limite de %d; "
            "diminua largura/profundidade ou aumente --tamanho-chunk"
            % (chunks_x * chunks_z, chunks_x, chunks_z, MAX_CHUNKS))
    return config


def _chunk_span(size_m, chunk_size_m):
    first = math.floor(-size_m / 2.0 / chunk_size_m)
    last = math.ceil(size_m / 2.0 / chunk_size_m) - 1
    return last - first + 1


def _hash01(seed, x_mm, z_mm, salt):
    """Hash deterministico 0..1 (splitmix64), sem random/hash().

    A entrada e a posicao do lote em milimetros: o mesmo lote gera o
    mesmo valor em qualquer execucao/plataforma, e mudar a seed muda
    ocupacao, altura e planta de forma independente por ``salt``.
    """
    mask = 0xFFFFFFFFFFFFFFFF
    value = (seed + 0x9E3779B97F4A7C15 + salt * 0xBF58476D1CE4E5B9) & mask
    value ^= (x_mm & mask) * 0x94D049BB133111EB & mask
    value ^= (z_mm & mask) * 0x2545F4914F6CDD1D & mask
    value = (value + 0x9E3779B97F4A7C15) & mask
    value = (value ^ (value >> 30)) * 0xBF58476D1CE4E5B9 & mask
    value = (value ^ (value >> 27)) * 0x94D049BB133111EB & mask
    value ^= value >> 31
    return value / float(1 << 64)


def _street_centers(size_m, spacing_m):
    """Centros das ruas ao longo de um eixo centrado na origem."""
    half = size_m / 2.0
    first = math.ceil((-half - _EPS) / spacing_m)
    last = math.floor((half + _EPS) / spacing_m)
    return [k * spacing_m for k in range(first, last + 1)]


def _block_spans(size_m, centers, street_width_m):
    """Intervalos livres entre faixas de rua, recortados na cidade."""
    half = size_m / 2.0
    spans = []
    cursor = -half
    for center in centers:
        band_start = max(-half, center - street_width_m / 2.0)
        band_end = min(half, center + street_width_m / 2.0)
        if band_start > cursor + _EPS:
            spans.append((cursor, band_start))
        cursor = max(cursor, band_end)
    if cursor < half - _EPS:
        spans.append((cursor, half))
    return spans


def _subdivide(span):
    """Divide um quarteirao em lotes de ~TARGET_LOT_M."""
    start, end = span
    length = end - start
    if length < MIN_LOT_M:
        return []
    count = max(1, int(round(length / TARGET_LOT_M)))
    step = length / count
    return [(start + i * step, start + (i + 1) * step)
            for i in range(count)]


def generate_city(config):
    """Gera o plano da cidade (ruas, lotes, predios) sem gravar nada."""
    validate_config(config)
    width = float(config.width_m)
    depth = float(config.depth_m)
    bounds = (-width / 2.0, -depth / 2.0, width / 2.0, depth / 2.0)

    centers_x = _street_centers(width, config.street_spacing_m)
    centers_z = _street_centers(depth, config.street_spacing_m)
    spans_x = _block_spans(width, centers_x, config.street_width_m)
    spans_z = _block_spans(depth, centers_z, config.street_width_m)

    streets = []
    for center in centers_x:
        streets.append(Street(
            orientation="vertical", center_m=center,
            width_m=float(config.street_width_m),
            start_m=bounds[1], end_m=bounds[3],
            bounds_m=(max(bounds[0], center - config.street_width_m / 2.0),
                      bounds[1],
                      min(bounds[2], center + config.street_width_m / 2.0),
                      bounds[3])))
    for center in centers_z:
        streets.append(Street(
            orientation="horizontal", center_m=center,
            width_m=float(config.street_width_m),
            start_m=bounds[0], end_m=bounds[2],
            bounds_m=(bounds[0],
                      max(bounds[1], center - config.street_width_m / 2.0),
                      bounds[2],
                      min(bounds[3], center + config.street_width_m / 2.0))))

    lots_x = [lot for span in spans_x for lot in _subdivide(span)]
    lots_z = [lot for span in spans_z for lot in _subdivide(span)]
    lot_count = len(lots_x) * len(lots_z)
    if lot_count > MAX_BUILDINGS:
        raise ValueError(
            "cidade geraria %d lotes, acima do limite de %d; diminua "
            "largura/profundidade ou aumente --ruas"
            % (lot_count, MAX_BUILDINGS))

    buildings = []
    min_height = min(3.0, 0.5 * config.max_height_m)
    for lot_z in lots_z:
        for lot_x in lots_x:
            lot_w = lot_x[1] - lot_x[0]
            lot_d = lot_z[1] - lot_z[0]
            center_x = (lot_x[0] + lot_x[1]) / 2.0
            center_z = (lot_z[0] + lot_z[1]) / 2.0
            x_mm = int(round(center_x * 1000.0))
            z_mm = int(round(center_z * 1000.0))
            occupancy = _hash01(config.seed, x_mm, z_mm, 1)
            if occupancy >= config.density:
                continue
            foot_w = lot_w * (0.62 + 0.30 * _hash01(
                config.seed, x_mm, z_mm, 2))
            foot_d = lot_d * (0.62 + 0.30 * _hash01(
                config.seed, x_mm, z_mm, 3))
            jitter_x = ((_hash01(config.seed, x_mm, z_mm, 4) - 0.5)
                        * max(0.0, lot_w - foot_w) * 0.7)
            jitter_z = ((_hash01(config.seed, x_mm, z_mm, 5) - 0.5)
                        * max(0.0, lot_d - foot_d) * 0.7)
            bx = center_x + jitter_x
            bz = center_z + jitter_z
            # Predios mais altos perto do centro, sem passar do teto.
            radial = min(1.0, math.sqrt(
                (bx / (width / 2.0)) ** 2 + (bz / (depth / 2.0)) ** 2)
                / math.sqrt(2.0))
            height = (config.max_height_m
                      * (0.32 + 0.68 * _hash01(config.seed, x_mm, z_mm, 6))
                      * (1.0 - 0.35 * radial))
            height = min(float(config.max_height_m),
                         max(min_height, height))
            buildings.append(Building(
                building_id="B%06d" % (len(buildings) + 1),
                lot_bounds_m=(lot_x[0], lot_z[0], lot_x[1], lot_z[1]),
                center_m=(bx, bz),
                footprint_m=(foot_w, foot_d),
                height_m=height,
                bounds_m=(bx - foot_w / 2.0, bz - foot_d / 2.0,
                          bx + foot_w / 2.0, bz + foot_d / 2.0)))

    return CityPlan(
        config=config, bounds_m=bounds, streets=tuple(streets),
        buildings=tuple(buildings), lot_count=lot_count,
        block_spans_x=tuple(spans_x), block_spans_z=tuple(spans_z))


def _intersect(a, b):
    """Intersecao de retangulos (xmin, zmin, xmax, zmax) ou None."""
    xmin = max(a[0], b[0])
    zmin = max(a[1], b[1])
    xmax = min(a[2], b[2])
    zmax = min(a[3], b[3])
    if xmax - xmin <= _EPS or zmax - zmin <= _EPS:
        return None
    return (xmin, zmin, xmax, zmax)


def _add_quad(vertices, indices, corners, normal, uvs, reverse=False):
    base = len(vertices)
    for corner, uv in zip(corners, uvs):
        vertices.append((corner[0], corner[1], corner[2],
                         normal[0], normal[1], normal[2], uv[0], uv[1]))
    if reverse:
        indices.extend((base, base + 2, base + 1,
                        base, base + 3, base + 2))
    else:
        indices.extend((base, base + 1, base + 2,
                        base, base + 2, base + 3))


def _add_flat_rect(vertices, indices, rect, y, origin):
    """Quad horizontal virado para cima, UV em tiles de 8 m do mundo."""
    xmin, zmin, xmax, zmax = rect
    ox, oz = origin
    corners = [(xmin - ox, y, zmin - oz), (xmax - ox, y, zmin - oz),
               (xmax - ox, y, zmax - oz), (xmin - ox, y, zmax - oz)]
    uvs = [(xmin / 8.0, zmin / 8.0), (xmax / 8.0, zmin / 8.0),
           (xmax / 8.0, zmax / 8.0), (xmin / 8.0, zmax / 8.0)]
    # Ordem (0,3,1)/(1,3,2) via reverse do quad padrao: normal +Y.
    base = len(vertices)
    for corner, uv in zip(corners, uvs):
        vertices.append((corner[0], corner[1], corner[2],
                         0.0, 1.0, 0.0, uv[0], uv[1]))
    indices.extend((base, base + 3, base + 1,
                    base + 1, base + 3, base + 2))


def _add_box(vertices, indices, rect, height, origin):
    """Caixa de predio sem face de baixo (5 faces, flat shading)."""
    xmin, zmin, xmax, zmax = rect
    ox, oz = origin
    x0, x1 = xmin - ox, xmax - ox
    z0, z1 = zmin - oz, zmax - oz
    h = height
    # Teto (+Y).
    _add_flat_rect(vertices, indices, rect, h, origin)
    # Sul (z minimo, normal -Z): ordem invertida.
    _add_quad(vertices, indices,
              [(x0, 0.0, z0), (x1, 0.0, z0), (x1, h, z0), (x0, h, z0)],
              (0.0, 0.0, -1.0),
              [(0.0, 0.0), ((x1 - x0) / 4.0, 0.0),
               ((x1 - x0) / 4.0, h / 4.0), (0.0, h / 4.0)],
              reverse=True)
    # Norte (z maximo, normal +Z).
    _add_quad(vertices, indices,
              [(x0, 0.0, z1), (x1, 0.0, z1), (x1, h, z1), (x0, h, z1)],
              (0.0, 0.0, 1.0),
              [(0.0, 0.0), ((x1 - x0) / 4.0, 0.0),
               ((x1 - x0) / 4.0, h / 4.0), (0.0, h / 4.0)])
    # Oeste (x minimo, normal -X).
    _add_quad(vertices, indices,
              [(x0, 0.0, z0), (x0, 0.0, z1), (x0, h, z1), (x0, h, z0)],
              (-1.0, 0.0, 0.0),
              [(0.0, 0.0), ((z1 - z0) / 4.0, 0.0),
               ((z1 - z0) / 4.0, h / 4.0), (0.0, h / 4.0)])
    # Leste (x maximo, normal +X): ordem invertida.
    _add_quad(vertices, indices,
              [(x1, 0.0, z0), (x1, 0.0, z1), (x1, h, z1), (x1, h, z0)],
              (1.0, 0.0, 0.0),
              [(0.0, 0.0), ((z1 - z0) / 4.0, 0.0),
               ((z1 - z0) / 4.0, h / 4.0), (0.0, h / 4.0)],
              reverse=True)


def chunk_file_name(coord_x, coord_z):
    return "chunk_%+04d_%+04d.mgck" % (coord_x, coord_z)


def build_chunks(plan):
    """Monta e valida todos os chunks em memoria (nada gravado)."""
    config = plan.config
    size = float(config.chunk_size_m)
    xmin, zmin, xmax, zmax = plan.bounds_m
    first_cx = math.floor(xmin / size)
    last_cx = math.ceil(xmax / size) - 1
    first_cz = math.floor(zmin / size)
    last_cz = math.ceil(zmax / size) - 1

    artifacts = []
    for cz in range(first_cz, last_cz + 1):
        for cx in range(first_cx, last_cx + 1):
            chunk_bounds = (cx * size, cz * size,
                            (cx + 1) * size, (cz + 1) * size)
            origin = (chunk_bounds[0], chunk_bounds[1])
            vertices = []
            indices = []
            colliders = []
            building_ids = []

            ground = _intersect(plan.bounds_m, chunk_bounds)
            if ground is not None:
                _add_flat_rect(vertices, indices, ground, 0.0, origin)
            # Calcada/quarteirao levemente acima do chao, rua acima
            # dela: evita z-fighting sem precisar de material no .mgck.
            for span_x in plan.block_spans_x:
                for span_z in plan.block_spans_z:
                    block = _intersect(
                        (span_x[0], span_z[0], span_x[1], span_z[1]),
                        chunk_bounds)
                    if block is not None:
                        _add_flat_rect(vertices, indices, block, 0.015,
                                       origin)
            for street in plan.streets:
                if street.orientation == "vertical":
                    rect = _intersect(street.bounds_m, chunk_bounds)
                    if rect is not None:
                        _add_flat_rect(vertices, indices, rect, 0.03,
                                       origin)
                else:
                    # Horizontal so sobre os quarteiroes em x: o
                    # cruzamento ja foi desenhado pela rua vertical.
                    for span_x in plan.block_spans_x:
                        rect = _intersect(
                            (span_x[0], street.bounds_m[1],
                             span_x[1], street.bounds_m[3]),
                            chunk_bounds)
                        if rect is not None:
                            _add_flat_rect(vertices, indices, rect, 0.03,
                                           origin)
            for building in plan.buildings:
                clipped = _intersect(building.bounds_m, chunk_bounds)
                if clipped is None:
                    continue
                building_ids.append(building.building_id)
                _add_box(vertices, indices, clipped,
                         building.height_m, origin)
                colliders.append((
                    clipped[0] - origin[0], 0.0, clipped[1] - origin[1],
                    clipped[2] - origin[0], building.height_m,
                    clipped[3] - origin[1]))

            data = chunk_tool.build_chunk_bytes(
                cx, cz, vertices, indices, colliders,
                chunk_tool.FLAG_STATIC)
            info = chunk_tool.parse_and_validate(data)
            _check_budget(info, cx, cz)
            artifacts.append(ChunkArtifact(
                coord_x=cx, coord_z=cz,
                file_name=chunk_file_name(cx, cz),
                bounds_m=chunk_bounds, data=data, info=info,
                building_ids=tuple(building_ids)))
    return artifacts


def _check_budget(info, coord_x, coord_z):
    """Garante o orcamento padrao do chunk_tool --budget por chunk."""
    limits = (
        ("bytes", info["total_bytes"],
         chunk_tool.BUDGET_DEFAULT_MAX_RAM_BYTES),
        ("vertices", info["vertex_count"],
         chunk_tool.BUDGET_DEFAULT_MAX_VERTICES),
        ("indices", info["index_count"],
         chunk_tool.BUDGET_DEFAULT_MAX_INDICES),
        ("colisores", info["collider_count"],
         chunk_tool.BUDGET_DEFAULT_MAX_COLLIDERS),
    )
    for name, value, limit in limits:
        if value > limit:
            raise ValueError(
                "chunk (%d, %d) estoura o orcamento padrao: %s=%d "
                "acima de %d; diminua --tamanho-chunk/--densidade ou "
                "aumente --ruas" % (coord_x, coord_z, name, value, limit))


def _rounded(values):
    return [round(float(value), 6) for value in values]


def build_manifest(plan, artifacts, mode="both"):
    """Manifesto deterministico: sem relogio e sem caminho absoluto."""
    config = plan.config
    size = float(config.chunk_size_m)
    chunks = []
    for artifact in artifacts:
        info = artifact.info
        chunks.append({
            "file": artifact.file_name,
            "coord": [artifact.coord_x, artifact.coord_z],
            "bounds_m": _rounded(artifact.bounds_m),
            "local_origin_m": _rounded(
                (artifact.coord_x * size, artifact.coord_z * size)),
            "vertex_count": info["vertex_count"],
            "index_count": info["index_count"],
            "triangle_count": info["index_count"] // 3,
            "collider_count": info["collider_count"],
            "bytes": info["total_bytes"],
            "checksum_fnv1a": "0x%08X" % info["checksum"],
            "sha256": hashlib.sha256(artifact.data).hexdigest(),
            "building_ids": list(artifact.building_ids),
        })
    buildings = []
    for building in plan.buildings:
        buildings.append({
            "id": building.building_id,
            "lot_bounds_m": _rounded(building.lot_bounds_m),
            "center_m": _rounded(building.center_m),
            "footprint_m": _rounded(building.footprint_m),
            "height_m": round(float(building.height_m), 6),
            "bounds_m": _rounded(building.bounds_m),
            "chunk": [math.floor(building.center_m[0] / size),
                      math.floor(building.center_m[1] / size)],
        })
    streets = [{
        "orientation": street.orientation,
        "center_m": round(float(street.center_m), 6),
        "width_m": round(float(street.width_m), 6),
        "start_m": round(float(street.start_m), 6),
        "end_m": round(float(street.end_m), 6),
        "bounds_m": _rounded(street.bounds_m),
    } for street in plan.streets]
    return {
        "format": MANIFEST_FORMAT,
        "version": MANIFEST_VERSION,
        "config": {
            "seed": config.seed,
            "width_m": config.width_m,
            "depth_m": config.depth_m,
            "density": config.density,
            "max_height_m": config.max_height_m,
            "street_spacing_m": config.street_spacing_m,
            "street_width_m": config.street_width_m,
            "chunk_size_m": config.chunk_size_m,
        },
        "bounds_m": _rounded(plan.bounds_m),
        "export": {
            "mode": mode,
            "chunk_files_exported": mode in ("both", "chunks"),
            "manifest_exported": mode in ("both", "manifest"),
        },
        "streets": streets,
        "buildings": buildings,
        "chunks": chunks,
        "totals": {
            "lots": plan.lot_count,
            "buildings": len(plan.buildings),
            "streets": len(plan.streets),
            "chunks": len(artifacts),
            "vertices": sum(a.info["vertex_count"] for a in artifacts),
            "indices": sum(a.info["index_count"] for a in artifacts),
            "triangles": sum(a.info["index_count"] // 3
                             for a in artifacts),
            "colliders": sum(a.info["collider_count"]
                             for a in artifacts),
            "chunk_bytes": sum(len(a.data) for a in artifacts),
        },
    }


def manifest_bytes(manifest):
    text = json.dumps(manifest, ensure_ascii=False, indent=2,
                      sort_keys=True) + "\n"
    return text.encode("utf-8")


def _prepare_output(output_dir, force):
    output = Path(output_dir)
    if output.exists() and not output.is_dir():
        raise ValueError("saida existe e nao e diretorio: %s" % output)
    if not output.exists():
        output.mkdir(parents=True)
        return output
    entries = list(output.iterdir())
    if entries and not force:
        raise ValueError(
            "diretorio de saida nao esta vazio: %s (use --forcar para "
            "substituir apenas chunk_*.mgck e %s gerados antes)"
            % (output, MANIFEST_NAME))
    if force:
        for entry in entries:
            if (entry.name == MANIFEST_NAME
                    or (entry.name.startswith("chunk_")
                        and entry.name.endswith(".mgck"))):
                if entry.is_dir() and not entry.is_symlink():
                    raise ValueError(
                        "nao vou apagar diretorio com nome de saida: %s"
                        % entry)
                entry.unlink()
    return output


def _write_atomic(path, data):
    handle = tempfile.NamedTemporaryFile(
        mode="wb", dir=str(path.parent), prefix=".tmp-",
        suffix=path.suffix, delete=False)
    tmp_name = handle.name
    try:
        with handle:
            handle.write(data)
        os.replace(tmp_name, path)
    except BaseException:
        try:
            os.unlink(tmp_name)
        except OSError:
            pass
        raise


def export_city(config, output_dir, force=False, mode="both"):
    """Gera, valida tudo em memoria e so entao grava a saida.

    mode: "both" (chunks + manifesto), "chunks" ou "manifest".
    Devolve {"manifest": dict, "output_dir": str, "files": [nomes]}.
    """
    if mode not in ("both", "chunks", "manifest"):
        raise ValueError("formato invalido: %r (use both/chunks/manifest)"
                         % (mode,))
    plan = generate_city(config)
    artifacts = build_chunks(plan)
    manifest = build_manifest(plan, artifacts, mode=mode)
    manifest_data = manifest_bytes(manifest)

    output = _prepare_output(output_dir, force)
    files = []
    if mode in ("both", "chunks"):
        for artifact in artifacts:
            _write_atomic(output / artifact.file_name, artifact.data)
            files.append(artifact.file_name)
    if mode in ("both", "manifest"):
        _write_atomic(output / MANIFEST_NAME, manifest_data)
        files.append(MANIFEST_NAME)
    return {"manifest": manifest, "output_dir": str(output),
            "files": files, "plan": plan, "artifacts": artifacts}


def render_preview(plan, max_cols=72, max_rows=36):
    """Previa ASCII deterministica: '#' predio, '=' rua, '.' vazio."""
    xmin, zmin, xmax, zmax = plan.bounds_m
    width = xmax - xmin
    depth = zmax - zmin
    cols = max(8, min(max_cols, int(math.ceil(width / 2.0))))
    rows = max(8, min(max_rows, int(math.ceil(depth / 4.0))))
    grid = [["."] * cols for _ in range(rows)]

    def mark(bounds, char):
        col0 = max(0, int(math.floor((bounds[0] - xmin) / width * cols)))
        col1 = min(cols - 1,
                   int(math.floor((bounds[2] - xmin) / width * cols)))
        # Linha 0 e o z maximo (norte no topo da previa).
        row0 = max(0, int(math.floor((zmax - bounds[3]) / depth * rows)))
        row1 = min(rows - 1,
                   int(math.floor((zmax - bounds[1]) / depth * rows)))
        for row in range(row0, row1 + 1):
            for col in range(col0, col1 + 1):
                grid[row][col] = char

    for street in plan.streets:
        mark(street.bounds_m, "=")
    for building in plan.buildings:
        mark(building.bounds_m, "#")
    return "\n".join("".join(row) for row in grid)


def _build_parser():
    parser = argparse.ArgumentParser(
        description="Editor inicial de cidade da MGEPS2: gera chunks "
                    ".mgck + manifesto JSON deterministicos, sem assets.")
    parser.add_argument("saida",
                        help="diretorio de saida (criado se nao existir)")
    parser.add_argument("--seed", type=int, default=1,
                        help="seed 0..4294967295 (padrao %(default)s)")
    parser.add_argument("--largura", "--width", dest="width",
                        type=float, default=128.0,
                        help="largura da cidade em metros, eixo x "
                             "(padrao %(default)s)")
    parser.add_argument("--profundidade", "--depth", dest="depth",
                        type=float, default=128.0,
                        help="profundidade da cidade em metros, eixo z "
                             "(padrao %(default)s)")
    parser.add_argument("--densidade", "--density", dest="density",
                        type=float, default=0.65,
                        help="probabilidade de lote com predio, 0..1 "
                             "(padrao %(default)s)")
    parser.add_argument("--altura-max", "--altura", "--max-height",
                        "--height", dest="max_height", type=float,
                        default=36.0,
                        help="altura maxima dos predios em metros "
                             "(padrao %(default)s)")
    parser.add_argument("--ruas", "--rua-espacamento",
                        "--street-spacing", dest="street_spacing",
                        type=float, default=32.0,
                        help="ruas a cada N metros (padrao %(default)s)")
    parser.add_argument("--rua-largura", "--street-width",
                        dest="street_width", type=float, default=8.0,
                        help="largura de cada rua em metros "
                             "(padrao %(default)s)")
    parser.add_argument("--tamanho-chunk", "--chunk-size",
                        dest="chunk_size", type=float,
                        default=DEFAULT_CHUNK_SIZE_M,
                        help="lado do chunk em metros (padrao "
                             "%(default)s, o CHUNK_SIZE do runtime)")
    parser.add_argument("--formato", "--format", dest="formato",
                        choices=["ambos", "both", "chunks", "manifesto",
                                 "manifest"],
                        default="ambos",
                        help="o que exportar (padrao %(default)s)")
    parser.add_argument("--forcar", "--force", dest="force",
                        action="store_true",
                        help="substituir chunk_*.mgck/%s ja existentes "
                             "na saida" % MANIFEST_NAME)
    parser.add_argument("--previa", "--preview", dest="preview",
                        action="store_true",
                        help="imprimir previa ASCII (# predio, = rua)")
    return parser


def main(argv=None):
    parser = _build_parser()
    args = parser.parse_args(argv)
    config = CityConfig(
        seed=args.seed, width_m=args.width, depth_m=args.depth,
        density=args.density, max_height_m=args.max_height,
        street_spacing_m=args.street_spacing,
        street_width_m=args.street_width, chunk_size_m=args.chunk_size)
    try:
        validate_config(config)
    except ValueError as error:
        parser.error(str(error))
    mode = {"ambos": "both", "both": "both", "chunks": "chunks",
            "manifesto": "manifest", "manifest": "manifest"}[args.formato]
    try:
        result = export_city(config, args.saida, force=args.force,
                             mode=mode)
    except (ValueError, OSError) as error:
        print("erro: %s" % error, file=sys.stderr)
        return 1
    manifest = result["manifest"]
    totals = manifest["totals"]
    if args.preview:
        print(render_preview(result["plan"]))
    print("cidade gerada: %s" % result["output_dir"])
    print("  seed=%d tamanho=%sx%s m densidade=%s altura-max=%s m "
          "ruas a cada %s m (largura %s m)"
          % (config.seed, config.width_m, config.depth_m,
             config.density, config.max_height_m,
             config.street_spacing_m, config.street_width_m))
    print("  lotes=%d predios=%d ruas=%d chunks=%d"
          % (totals["lots"], totals["buildings"], totals["streets"],
             totals["chunks"]))
    print("  vertices=%d triangulos=%d colisores=%d bytes em chunks=%d"
          % (totals["vertices"], totals["triangles"],
             totals["colliders"], totals["chunk_bytes"]))
    print("  arquivos: %s" % ", ".join(result["files"]))
    if float(config.chunk_size_m) != DEFAULT_CHUNK_SIZE_M:
        print("  aviso: tamanho-chunk %s difere do CHUNK_SIZE atual "
              "do runtime (%s m)" % (config.chunk_size_m,
                                     DEFAULT_CHUNK_SIZE_M))
    return 0


if __name__ == "__main__":
    sys.exit(main())
