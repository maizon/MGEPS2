#!/usr/bin/env python3
"""Ferramenta host de chunk da MGEPS2 (so stdlib, codigo original).

Gera um chunk de teste deterministico no MESMO formato binario que o
C le (ver include/mgeps2/chunk_io.h) e imprime o relatorio de
orcamento RAM/VRAM. Modo --check valida um arquivo existente,
incluindo o checksum FNV-1a.

Layout (little-endian, header de 40 bytes):
  0  4s  magic "MGCK"
  4  H   versao (1)
  6  H   tamanho do header (40)
  8  i   coord_x
  12 i   coord_z
  16 I   vertex_count
  20 I   index_count (multiplo de 3)
  24 I   collider_count
  28 I   total_bytes
  32 I   checksum FNV-1a de tudo, com este campo zerado no calculo
  36 I   flags
  40 ..  vertices (32 B cada: pos 3f, normal 3f, uv 2f),
         indices (u32 cada), colisores AABB (24 B cada: min 3f, max 3f)

Uso:
  python3 tools/chunk_tool.py /tmp/chunk_teste.bin
  python3 tools/chunk_tool.py --check /tmp/chunk_teste.bin
  python3 tools/chunk_tool.py --budget /tmp/chunk_teste.bin
  python3 tools/chunk_tool.py --budget modelo.obj --max-ram-bytes 524288
  python3 tools/chunk_tool.py --report /tmp/chunk_teste.bin
  python3 tools/chunk_tool.py --cx 3 --cz -2 --grid 33 saida.bin

--budget valida limites configuraveis (RAM do chunk, VRAM de textura
estimada, vertices, indices, colisores e tempo de carga na midia
escolhida, DISCO por padrao) e sai != 0 listando cada estouro.
--report resume a cena (bounds, contagens, bytes por secao,
densidade e tempo de streaming por midia).
"""

import argparse
import math
import struct
import sys

MAGIC = b"MGCK"
FORMAT_VERSION = 1
HEADER_BYTES = 40
VERTEX_BYTES = 32
INDEX_BYTES = 4
COLLIDER_BYTES = 24
MAX_VERTICES = 262144
MAX_INDICES = 786432
MAX_COLLIDERS = 16384
MAX_BYTES = 8 * 1024 * 1024
FLAGS_KNOWN = 0x00000001
FLAG_STATIC = 0x00000001

RAM_TOTAL = 32 * 1024 * 1024
VRAM_TOTAL = 4 * 1024 * 1024

# Mesmos perfis de midia do C (src/chunk_io.c): nome, bytes/s, raio, orcamento/frame.
MEDIA_PROFILES = [
    ("USB", 750 * 1024, 90.0, 8 * 1024),
    ("DISCO", 11 * 1024 * 1024 // 4, 110.0, 32 * 1024),
    ("HDD", 18 * 1024 * 1024, 260.0, 128 * 1024),
]
MEDIA_BY_NAME = {profile[0]: profile for profile in MEDIA_PROFILES}

# Orcamento padrao por chunk, coerente com o PS2 (32 MB RAM / 4 MB VRAM)
# e com o perfil DISCO (2,75 MiB/s) como midia alvo de streaming:
# - RAM 1 MiB/chunk deixa espaco para engine + grade de chunks residentes;
# - VRAM 512 KiB/chunk para textura (o resto da VRAM vai para framebuffer/Z);
# - 16384 vertices (512 KiB) + 49152 indices (192 KiB) + 512 colisores
#   (12 KiB) somam ~716 KiB, dentro do teto de RAM acima;
# - carga em ate 0,5 s via DISCO (~1,375 MiB a 2,75 MiB/s).
BUDGET_DEFAULT_MAX_RAM_BYTES = 1 * 1024 * 1024
BUDGET_DEFAULT_MAX_VRAM_BYTES = 512 * 1024
BUDGET_DEFAULT_MAX_VERTICES = 16384
BUDGET_DEFAULT_MAX_INDICES = 49152
BUDGET_DEFAULT_MAX_COLLIDERS = 512
BUDGET_DEFAULT_MAX_LOAD_SECONDS = 0.5
BUDGET_DEFAULT_MEDIA = "DISCO"
# Textura estimada: um atlas por chunk quando ha UVs em uso.
BUDGET_DEFAULT_TEXTURE_WIDTH = 256
BUDGET_DEFAULT_TEXTURE_HEIGHT = 256
BUDGET_DEFAULT_TEXTURE_BYTES_PER_PIXEL = 4

HEADER_STRUCT = struct.Struct("<4sHHiiIIIIII")
assert HEADER_STRUCT.size == HEADER_BYTES, HEADER_STRUCT.size
VERTEX_STRUCT = struct.Struct("<8f")
INDEX_STRUCT = struct.Struct("<I")
COLLIDER_STRUCT = struct.Struct("<6f")


def fnv1a(data):
    """FNV-1a 32 bits, igual ao mge_chunk_checksum do C."""
    hash_value = 2166136261
    for byte in data:
        hash_value ^= byte
        hash_value = (hash_value * 16777619) & 0xFFFFFFFF
    return hash_value


def serialized_size(vertex_count, index_count, collider_count):
    return (
        HEADER_BYTES
        + vertex_count * VERTEX_BYTES
        + index_count * INDEX_BYTES
        + collider_count * COLLIDER_BYTES
    )


def build_chunk_bytes(coord_x, coord_z, vertices, indices, colliders, flags):
    """Monta o arquivo inteiro em memoria, com checksum no fim."""
    total = serialized_size(len(vertices), len(indices), len(colliders))
    out = bytearray()
    out += HEADER_STRUCT.pack(
        MAGIC,
        FORMAT_VERSION,
        HEADER_BYTES,
        coord_x,
        coord_z,
        len(vertices),
        len(indices),
        len(colliders),
        total,
        0,  # checksum: entra zerado no calculo
        flags,
    )
    for vertex in vertices:
        out += VERTEX_STRUCT.pack(*vertex)
    for index in indices:
        out += INDEX_STRUCT.pack(index)
    for collider in colliders:
        out += COLLIDER_STRUCT.pack(*collider)
    assert len(out) == total
    checksum = fnv1a(out)
    struct.pack_into("<I", out, 32, checksum)
    return bytes(out)


def terrain_height(x, z):
    """Altura procedural deterministica: soma de senos, sem assets."""
    return (
        1.6 * math.sin(x * 0.11) * math.cos(z * 0.09)
        + 0.7 * math.sin((x + z) * 0.23)
        + 0.25 * math.cos(x * 0.51 - z * 0.37)
    )


def generate_test_chunk(coord_x, coord_z, grid):
    """Grade de terreno grid x grid vertices + colisores em grade.

    Deterministico: mesma entrada, mesmo arquivo, byte a byte.
    O chunk cobre 64 m x 64 m centrado na origem local.
    """
    if grid < 2:
        raise ValueError("grid precisa ser >= 2")
    size_m = 64.0
    step = size_m / (grid - 1)
    origin = -size_m / 2.0

    vertices = []
    for gz in range(grid):
        for gx in range(grid):
            x = origin + gx * step
            z = origin + gz * step
            y = terrain_height(x, z)
            # Normal por diferenca finita da altura.
            eps = 0.5
            dx = terrain_height(x + eps, z) - terrain_height(x - eps, z)
            dz = terrain_height(x, z + eps) - terrain_height(x, z - eps)
            nx, ny, nz = -dx / (2.0 * eps), 1.0, -dz / (2.0 * eps)
            length = math.sqrt(nx * nx + ny * ny + nz * nz)
            vertices.append(
                (
                    x,
                    y,
                    z,
                    nx / length,
                    ny / length,
                    nz / length,
                    gx / (grid - 1),
                    gz / (grid - 1),
                )
            )

    indices = []
    for gz in range(grid - 1):
        for gx in range(grid - 1):
            a = gz * grid + gx
            b = a + 1
            c = a + grid
            d = c + 1
            indices.extend((a, c, b, b, c, d))

    # Colisores: 4x4 caixas baixas sobre o terreno, posicoes fixas.
    colliders = []
    for cz in range(4):
        for cx in range(4):
            x = -24.0 + cx * 16.0
            z = -24.0 + cz * 16.0
            base = terrain_height(x, z)
            colliders.append(
                (x - 2.0, base, z - 2.0, x + 2.0, base + 3.0, z + 2.0)
            )

    return build_chunk_bytes(
        coord_x, coord_z, vertices, indices, colliders, FLAG_STATIC
    )


def convert_obj(coord_x, coord_z, obj_text):
    """Converte malha Wavefront OBJ (v/vt/f) para chunk .mgck.

    Triangula faces em leque, normal flat por triangulo, um colisor
    AABB com os limites da malha. Sem asset embutido: o OBJ e do usuario.
    """
    positions = []
    uvs = []
    vertices = []
    indices = []
    for line in obj_text.splitlines():
        parts = line.split()
        if not parts:
            continue
        if parts[0] == "v" and len(parts) >= 4:
            positions.append(tuple(float(v) for v in parts[1:4]))
        elif parts[0] == "vt" and len(parts) >= 3:
            uvs.append((float(parts[1]), float(parts[2])))
        elif parts[0] == "f" and len(parts) >= 4:
            corners = []
            for token in parts[1:]:
                fields = token.split("/")
                vi = int(fields[0]) - 1
                ti = int(fields[1]) - 1 if len(fields) > 1 and fields[1] else -1
                if vi < 0 or vi >= len(positions):
                    raise ValueError("indice de vertice fora da faixa: %s" % token)
                corners.append((vi, ti))
            for k in range(1, len(corners) - 1):
                tri = (corners[0], corners[k], corners[k + 1])
                a = positions[tri[0][0]]
                b = positions[tri[1][0]]
                c = positions[tri[2][0]]
                ux, uy, uz = b[0] - a[0], b[1] - a[1], b[2] - a[2]
                vx, vy, vz = c[0] - a[0], c[1] - a[1], c[2] - a[2]
                nx = uy * vz - uz * vy
                ny = uz * vx - ux * vz
                nz = ux * vy - uy * vx
                length = math.sqrt(nx * nx + ny * ny + nz * nz) or 1.0
                for vi, ti in tri:
                    u, v = uvs[ti] if 0 <= ti < len(uvs) else (0.0, 0.0)
                    pos = positions[vi]
                    indices.append(len(vertices))
                    vertices.append(
                        (pos[0], pos[1], pos[2],
                         nx / length, ny / length, nz / length, u, v)
                    )
    if not vertices:
        raise ValueError("OBJ sem faces validas")
    xs = [v[0] for v in vertices]
    ys = [v[1] for v in vertices]
    zs = [v[2] for v in vertices]
    colliders = [(min(xs), min(ys), min(zs), max(xs), max(ys), max(zs))]
    return build_chunk_bytes(coord_x, coord_z, vertices, indices,
                             colliders, FLAG_STATIC)


class ChunkError(Exception):
    pass


def parse_and_validate(data):
    """Valida igual ao C e devolve um dict com o header. Erro = ChunkError."""
    if len(data) < HEADER_BYTES:
        raise ChunkError("arquivo menor que o header (%d bytes)" % len(data))
    (
        magic,
        version,
        header_bytes,
        coord_x,
        coord_z,
        vertex_count,
        index_count,
        collider_count,
        total_bytes,
        checksum,
        flags,
    ) = HEADER_STRUCT.unpack_from(data, 0)

    if magic != MAGIC:
        raise ChunkError("magic errado: %r (esperado %r)" % (magic, MAGIC))
    if version != FORMAT_VERSION or header_bytes != HEADER_BYTES:
        raise ChunkError(
            "versao/header nao suportado: versao=%d header=%d"
            % (version, header_bytes)
        )
    if vertex_count > MAX_VERTICES or index_count > MAX_INDICES or collider_count > MAX_COLLIDERS:
        raise ChunkError(
            "contagem acima do limite: v=%d i=%d c=%d"
            % (vertex_count, index_count, collider_count)
        )
    if index_count % 3 != 0:
        raise ChunkError("index_count nao e multiplo de 3: %d" % index_count)
    if vertex_count == 0 and index_count != 0:
        raise ChunkError("indices sem vertices")
    expected = serialized_size(vertex_count, index_count, collider_count)
    if expected > MAX_BYTES:
        raise ChunkError("chunk acima do limite de %d bytes" % MAX_BYTES)
    if total_bytes != expected:
        raise ChunkError(
            "total_bytes=%d nao bate com as secoes (%d)" % (total_bytes, expected)
        )
    if len(data) < total_bytes:
        raise ChunkError(
            "arquivo truncado: %d bytes, declarado %d" % (len(data), total_bytes)
        )
    if len(data) > total_bytes:
        raise ChunkError(
            "lixo depois do chunk: %d bytes, declarado %d"
            % (len(data), total_bytes)
        )
    # Secoes dentro do arquivo, na ordem e sem sobreposicao: cada secao
    # precisa comecar onde a anterior termina e terminar dentro do
    # total declarado (e, portanto, dentro do arquivo ja conferido).
    sections = []
    offset = HEADER_BYTES
    for name, count, item_bytes in (
        ("vertices", vertex_count, VERTEX_BYTES),
        ("indices", index_count, INDEX_BYTES),
        ("colisores", collider_count, COLLIDER_BYTES),
    ):
        end = offset + count * item_bytes
        if offset < HEADER_BYTES or end < offset or end > total_bytes:
            raise ChunkError(
                "secao %s fora do arquivo: bytes %d..%d, total %d"
                % (name, offset, end, total_bytes)
            )
        sections.append((name, offset, end))
        offset = end
    if offset != total_bytes:
        raise ChunkError(
            "secoes terminam em %d, total declarado %d" % (offset, total_bytes)
        )

    zeroed = bytearray(data)
    zeroed[32:36] = b"\x00\x00\x00\x00"
    real_checksum = fnv1a(zeroed)
    if real_checksum != checksum:
        raise ChunkError(
            "checksum nao bate: gravado 0x%08X, calculado 0x%08X"
            % (checksum, real_checksum)
        )
    if flags & ~FLAGS_KNOWN:
        raise ChunkError("flags desconhecidas: 0x%08X" % flags)

    # Conteudo: posicoes, normais e UVs finitos (sem NaN/inf), indices
    # dentro da faixa de vertices e colisores finitos com min <= max.
    # UV fora de 0..1 e permitido (tiling); so o nao-finito e rejeitado.
    vertex_names = ("posicao.x", "posicao.y", "posicao.z",
                    "normal.x", "normal.y", "normal.z", "uv.u", "uv.v")
    section_offsets = {name: start for name, start, _end in sections}
    vertices = []
    base = section_offsets["vertices"]
    for i in range(vertex_count):
        vertex = VERTEX_STRUCT.unpack_from(data, base + i * VERTEX_BYTES)
        for component, value in enumerate(vertex):
            if not math.isfinite(value):
                raise ChunkError(
                    "vertice %d com %s nao finito (NaN/inf): %r"
                    % (i, vertex_names[component], value)
                )
        vertices.append(vertex)
    indices = []
    base = section_offsets["indices"]
    for i in range(index_count):
        (index,) = INDEX_STRUCT.unpack_from(data, base + i * INDEX_BYTES)
        if index >= vertex_count:
            raise ChunkError(
                "indice %d fora da faixa: %d >= %d vertices"
                % (i, index, vertex_count)
            )
        indices.append(index)
    colliders = []
    base = section_offsets["colisores"]
    for i in range(collider_count):
        box = COLLIDER_STRUCT.unpack_from(data, base + i * COLLIDER_BYTES)
        for component, value in enumerate(box):
            if not math.isfinite(value):
                raise ChunkError(
                    "colisor %d com componente %d nao finito (NaN/inf): %r"
                    % (i, component, value)
                )
        if box[0] > box[3] or box[1] > box[4] or box[2] > box[5]:
            raise ChunkError("colisor %d com min > max" % i)
        colliders.append(box)

    return {
        "coord_x": coord_x,
        "coord_z": coord_z,
        "vertex_count": vertex_count,
        "index_count": index_count,
        "collider_count": collider_count,
        "total_bytes": total_bytes,
        "checksum": checksum,
        "flags": flags,
        "vertices": vertices,
        "indices": indices,
        "colliders": colliders,
        "sections": sections,
    }


def print_budget_report(info):
    vertex_bytes = info["vertex_count"] * VERTEX_BYTES
    index_bytes = info["index_count"] * INDEX_BYTES
    collider_bytes = info["collider_count"] * COLLIDER_BYTES
    total = info["total_bytes"]
    print(
        "chunk (%d, %d) flags=0x%08X checksum=0x%08X"
        % (info["coord_x"], info["coord_z"], info["flags"], info["checksum"])
    )
    print(
        "  vertices : %8d  (%7d bytes)" % (info["vertex_count"], vertex_bytes)
    )
    print(
        "  indices  : %8d  (%7d bytes, %d triangulos)"
        % (info["index_count"], index_bytes, info["index_count"] // 3)
    )
    print(
        "  colisores: %8d  (%7d bytes)" % (info["collider_count"], collider_bytes)
    )
    print("  header   : %8s  (%7d bytes)" % ("-", HEADER_BYTES))
    print("  total    : %8s  (%7d bytes = %.1f KiB)" % ("-", total, total / 1024.0))
    print(
        "  orcamento: %.3f%% da RAM (32 MB) | %.3f%% da VRAM (4 MB)"
        % (100.0 * total / RAM_TOTAL, 100.0 * total / VRAM_TOTAL)
    )
    for name, bytes_per_second, radius, frame_budget in MEDIA_PROFILES:
        ticks = (total + frame_budget - 1) // frame_budget
        print(
            "  leitura %-3s: %.3f s estimados, %d ticks (orcamento %d B/frame, raio %.0f m)"
            % (name, total / bytes_per_second, ticks, frame_budget, radius)
        )


def estimate_texture_vram_bytes(info, texture_width, texture_height,
                                bytes_per_pixel, mipmaps=True):
    """VRAM de textura estimada: um atlas por chunk, se houver UV em uso.

    O .mgck nao guarda textura; a estimativa assume um atlas de
    texture_width x texture_height (padrao 256x256, 4 B/px) com cadeia
    de mipmaps completa (+1/3). Sem UV em uso (todos 0,0), estima 0.
    """
    if texture_width <= 0 or texture_height <= 0 or bytes_per_pixel <= 0:
        return 0
    uv_used = any(vertex[6] != 0.0 or vertex[7] != 0.0
                  for vertex in info.get("vertices", []))
    if not uv_used:
        return 0
    base = texture_width * texture_height * bytes_per_pixel
    if mipmaps:
        return (base * 4 + 2) // 3  # teto de base * 4/3
    return base


def media_load_seconds(total_bytes, media_name):
    return total_bytes / MEDIA_BY_NAME[media_name][1]


def evaluate_budget(info, limits):
    """Compara o chunk com os limites; devolve (metricas, estouros).

    metricas: lista de (nome, valor, limite, unidade) na ordem de
    exibicao. estouros: lista de textos, um por limite excedido
    (todos sao listados, nao so o primeiro).
    """
    texture_vram = estimate_texture_vram_bytes(
        info, limits["texture_width"], limits["texture_height"],
        limits["texture_bytes_per_pixel"], limits["mipmaps"])
    load_seconds = media_load_seconds(info["total_bytes"], limits["media"])
    metrics = [
        ("RAM do chunk", info["total_bytes"], limits["max_ram_bytes"], "bytes"),
        ("VRAM de textura estimada", texture_vram,
         limits["max_vram_bytes"], "bytes"),
        ("vertices", info["vertex_count"], limits["max_vertices"], ""),
        ("indices", info["index_count"], limits["max_indices"], ""),
        ("colisores", info["collider_count"], limits["max_colliders"], ""),
        ("tempo de carga %s" % limits["media"], load_seconds,
         limits["max_load_seconds"], "s"),
    ]
    violations = []
    for name, value, limit, unit in metrics:
        if value > limit:
            violations.append(
                "%s: %s%s acima do limite de %s%s (excesso de %s%s)"
                % (name, _format_metric(value), (" " + unit) if unit else "",
                   _format_metric(limit), (" " + unit) if unit else "",
                   _format_metric(value - limit), (" " + unit) if unit else ""))
    return metrics, violations


def _format_metric(value):
    if isinstance(value, float):
        return "%.6g" % value
    return "%d" % value


def print_budget_validation(info, limits, source):
    """Relatorio de orcamento completo; devolve a lista de estouros."""
    metrics, violations = evaluate_budget(info, limits)
    print("budget: %s" % source)
    print_budget_report(info)
    print(
        "  textura estimada: atlas %dx%d, %d B/px, mipmaps %s"
        % (limits["texture_width"], limits["texture_height"],
           limits["texture_bytes_per_pixel"],
           "sim" if limits["mipmaps"] else "nao"))
    for name, value, limit, unit in metrics:
        status = "ESTOURO" if value > limit else "ok"
        percent = 100.0 * value / limit if limit else 0.0
        print(
            "  %-26s: %s%s / limite %s%s (%.1f%%) %s"
            % (name, _format_metric(value), (" " + unit) if unit else "",
               _format_metric(limit), (" " + unit) if unit else "",
               percent, status))
    print(
        "  contexto PS2: RAM total %d bytes (32 MB), VRAM total %d bytes (4 MB)"
        % (RAM_TOTAL, VRAM_TOTAL))
    if violations:
        print("budget FALHOU: %d estouro(s)" % len(violations))
        for violation in violations:
            print("  ESTOURO: %s" % violation)
    else:
        print("budget ok: dentro de todos os limites")
    return violations


def print_scene_report(info, source):
    """Resumo da cena: bounds, contagens, secoes, densidade, streaming."""
    vertices = info.get("vertices", [])
    colliders = info.get("colliders", [])
    triangles = info["index_count"] // 3
    print("report: %s" % source)
    print(
        "chunk (%d, %d) flags=0x%08X checksum=0x%08X"
        % (info["coord_x"], info["coord_z"], info["flags"], info["checksum"]))
    print("  vertices : %d" % info["vertex_count"])
    print("  indices  : %d" % info["index_count"])
    print("  triangulos: %d" % triangles)
    print("  colisores: %d" % info["collider_count"])
    total = info["total_bytes"]
    print("  bytes por secao:")
    print("    header   : %d bytes (%.1f%%)" % (HEADER_BYTES, 100.0 * HEADER_BYTES / total))
    for name, start, end in info.get("sections", []):
        size = end - start
        print("    %-9s: %d bytes (%.1f%%, offset %d..%d)"
              % (name, size, 100.0 * size / total, start, end))
    print("    total    : %d bytes (%.1f KiB)" % (total, total / 1024.0))
    if vertices:
        mins = [min(v[axis] for v in vertices) for axis in range(3)]
        maxs = [max(v[axis] for v in vertices) for axis in range(3)]
        sizes = [maxs[axis] - mins[axis] for axis in range(3)]
        for axis, label in enumerate("xyz"):
            print("  bounds %s: %.3f .. %.3f (%.3f m)"
                  % (label, mins[axis], maxs[axis], sizes[axis]))
        print("  centro   : (%.3f, %.3f, %.3f)"
              % tuple((mins[a] + maxs[a]) / 2.0 for a in range(3)))
        footprint = sizes[0] * sizes[2]
        if footprint > 0:
            print("  area XZ  : %.3f m2" % footprint)
            print("  densidade: %.4f triangulos/m2" % (triangles / footprint))
            print("             %.4f vertices/m2"
                  % (info["vertex_count"] / footprint))
        else:
            print("  densidade: n/a (area XZ nula)")
    else:
        print("  bounds   : n/a (sem vertices)")
        print("  densidade: n/a (sem vertices)")
    if colliders:
        cmin = [min(box[axis] for box in colliders) for axis in range(3)]
        cmax = [max(box[axis + 3] for box in colliders) for axis in range(3)]
        print("  bounds colisores: (%.3f, %.3f, %.3f) .. (%.3f, %.3f, %.3f)"
              % (cmin[0], cmin[1], cmin[2], cmax[0], cmax[1], cmax[2]))
    print("  streaming estimado:")
    for name, bytes_per_second, radius, frame_budget in MEDIA_PROFILES:
        ticks = (total + frame_budget - 1) // frame_budget
        print(
            "    %-3s: %.4f s (%.2f MiB/s, %d ticks de %d B/frame, raio %.0f m)"
            % (name, total / bytes_per_second,
               bytes_per_second / (1024.0 * 1024.0), ticks,
               frame_budget, radius))


def load_chunk_info(path, coord_x=0, coord_z=0, allow_obj=True):
    """Le um .mgck (validando) ou converte um OBJ em memoria e valida.

    Devolve (info, rotulo_da_fonte). Erro de formato = ChunkError;
    erro de leitura/conversao = OSError/ValueError.
    """
    with open(path, "rb") as handle:
        data = handle.read()
    if data.startswith(MAGIC):
        return parse_and_validate(data), path
    # Nao e .mgck: tenta OBJ (extensao ou conteudo textual com v/f).
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        text = None
    looks_obj = allow_obj and (path.lower().endswith(".obj") or (
        text is not None
        and any(line.split()[:1] in (["v"], ["f"])
                for line in text.splitlines())))
    if looks_obj and text is not None:
        converted = convert_obj(coord_x, coord_z, text)
        return parse_and_validate(converted), "%s (OBJ convertido)" % path
    # Deixa o validador dar a mensagem de formato (magic etc.).
    return parse_and_validate(data), path


def main(argv):
    parser = argparse.ArgumentParser(
        description="Gera/valida chunk de teste da MGEPS2 (.mgck)"
    )
    parser.add_argument(
        "path",
        help="arquivo de saida (ou de entrada com --check/--budget/--report)")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument(
        "--check",
        action="store_true",
        help="valida o arquivo existente (magic, versao, tamanhos, checksum, "
             "secoes, indices e floats finitos)",
    )
    modes.add_argument(
        "--budget",
        action="store_true",
        help="valida o orcamento de um .mgck ou OBJ; sai != 0 listando "
             "cada estouro",
    )
    modes.add_argument(
        "--report",
        action="store_true",
        help="resume a cena de um .mgck (bounds, contagens, secoes, "
             "densidade, streaming por midia)",
    )
    parser.add_argument("--max-ram-bytes", type=int,
                        default=BUDGET_DEFAULT_MAX_RAM_BYTES,
                        help="limite de RAM do chunk em bytes (padrao %(default)d)")
    parser.add_argument("--max-vram-bytes", type=int,
                        default=BUDGET_DEFAULT_MAX_VRAM_BYTES,
                        help="limite de VRAM de textura estimada em bytes "
                             "(padrao %(default)d)")
    parser.add_argument("--max-vertices", type=int,
                        default=BUDGET_DEFAULT_MAX_VERTICES,
                        help="limite de vertices (padrao %(default)d)")
    parser.add_argument("--max-indices", type=int,
                        default=BUDGET_DEFAULT_MAX_INDICES,
                        help="limite de indices (padrao %(default)d)")
    parser.add_argument("--max-colliders", type=int,
                        default=BUDGET_DEFAULT_MAX_COLLIDERS,
                        help="limite de colisores (padrao %(default)d)")
    parser.add_argument("--max-load-seconds", type=float,
                        default=BUDGET_DEFAULT_MAX_LOAD_SECONDS,
                        help="limite de tempo de carga na midia em segundos "
                             "(padrao %(default)s)")
    parser.add_argument("--media", choices=sorted(MEDIA_BY_NAME),
                        default=BUDGET_DEFAULT_MEDIA,
                        help="midia do tempo de carga do --budget "
                             "(padrao %(default)s, 2,75 MiB/s)")
    parser.add_argument("--texture-width", type=int,
                        default=BUDGET_DEFAULT_TEXTURE_WIDTH,
                        help="largura do atlas estimado (padrao %(default)d)")
    parser.add_argument("--texture-height", type=int,
                        default=BUDGET_DEFAULT_TEXTURE_HEIGHT,
                        help="altura do atlas estimado (padrao %(default)d)")
    parser.add_argument("--texture-bytes-per-pixel", type=int,
                        default=BUDGET_DEFAULT_TEXTURE_BYTES_PER_PIXEL,
                        help="bytes por pixel do atlas estimado "
                             "(padrao %(default)d)")
    parser.add_argument("--no-mipmaps", action="store_true",
                        help="nao somar a cadeia de mipmaps (+1/3) na "
                             "VRAM estimada")
    parser.add_argument("--cx", type=int, default=0, help="coordenada X do chunk")
    parser.add_argument("--cz", type=int, default=0, help="coordenada Z do chunk")
    parser.add_argument(
        "--grid",
        type=int,
        default=33,
        help="vertices por lado da grade de teste (padrao 33)",
    )
    parser.add_argument(
        "--obj",
        metavar="ARQUIVO.obj",
        help="converte malha OBJ do usuario para chunk .mgck",
    )
    args = parser.parse_args(argv)

    if args.check or args.budget or args.report:
        mode = "check" if args.check else "budget" if args.budget else "report"
        # --obj explicito tambem serve de entrada nesses modos.
        source_path = args.obj if args.obj else args.path
        try:
            # --check puro continua exigindo .mgck (compatibilidade);
            # OBJ entra em --budget/--report ou via --obj explicito.
            info, source = load_chunk_info(
                source_path, args.cx, args.cz,
                allow_obj=not args.check or bool(args.obj))
        except OSError as error:
            print("erro: nao consegui ler %s: %s" % (source_path, error),
                  file=sys.stderr)
            return 1
        except (ChunkError, ValueError) as error:
            print("%s FALHOU em %s: %s" % (mode, source_path, error),
                  file=sys.stderr)
            return 1
        if args.check:
            print("check ok: %s" % source)
            print_budget_report(info)
            return 0
        if args.report:
            print_scene_report(info, source)
            return 0
        limits = {
            "max_ram_bytes": args.max_ram_bytes,
            "max_vram_bytes": args.max_vram_bytes,
            "max_vertices": args.max_vertices,
            "max_indices": args.max_indices,
            "max_colliders": args.max_colliders,
            "max_load_seconds": args.max_load_seconds,
            "media": args.media,
            "texture_width": args.texture_width,
            "texture_height": args.texture_height,
            "texture_bytes_per_pixel": args.texture_bytes_per_pixel,
            "mipmaps": not args.no_mipmaps,
        }
        for name in ("max_ram_bytes", "max_vram_bytes", "max_vertices",
                     "max_indices", "max_colliders", "texture_width",
                     "texture_height", "texture_bytes_per_pixel"):
            if limits[name] < 0:
                parser.error("--%s nao pode ser negativo" % name.replace("_", "-"))
        if limits["max_load_seconds"] < 0:
            parser.error("--max-load-seconds nao pode ser negativo")
        violations = print_budget_validation(info, limits, source)
        return 1 if violations else 0

    try:
        if args.obj:
            with open(args.obj, "r") as handle:
                data = convert_obj(args.cx, args.cz, handle.read())
        else:
            data = generate_test_chunk(args.cx, args.cz, args.grid)
    except (ValueError, OSError) as error:
        print("erro: %s" % error, file=sys.stderr)
        return 1
    # Autochecagem: o que a ferramenta gera, ela mesma valida.
    info = parse_and_validate(data)
    try:
        with open(args.path, "wb") as handle:
            handle.write(data)
    except OSError as error:
        print("erro: nao consegui gravar %s: %s" % (args.path, error), file=sys.stderr)
        return 1
    print("gerado: %s" % args.path)
    print_budget_report(info)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
