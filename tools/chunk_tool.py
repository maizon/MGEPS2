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
  python3 tools/chunk_tool.py --cx 3 --cz -2 --grid 33 saida.bin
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
    ("SMB", 11 * 1024 * 1024 // 4, 110.0, 32 * 1024),
    ("HDD", 18 * 1024 * 1024, 260.0, 128 * 1024),
]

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

    offset = HEADER_BYTES
    for i in range(vertex_count):
        vertex = VERTEX_STRUCT.unpack_from(data, offset + i * VERTEX_BYTES)
        if not all(math.isfinite(value) for value in vertex):
            raise ChunkError("vertice %d com float nao finito" % i)
    offset += vertex_count * VERTEX_BYTES
    for i in range(index_count):
        (index,) = INDEX_STRUCT.unpack_from(data, offset + i * INDEX_BYTES)
        if index >= vertex_count:
            raise ChunkError(
                "indice %d fora da faixa: %d >= %d vertices"
                % (i, index, vertex_count)
            )
    offset += index_count * INDEX_BYTES
    for i in range(collider_count):
        box = COLLIDER_STRUCT.unpack_from(data, offset + i * COLLIDER_BYTES)
        if not all(math.isfinite(value) for value in box):
            raise ChunkError("colisor %d com float nao finito" % i)
        if box[0] > box[3] or box[1] > box[4] or box[2] > box[5]:
            raise ChunkError("colisor %d com min > max" % i)

    return {
        "coord_x": coord_x,
        "coord_z": coord_z,
        "vertex_count": vertex_count,
        "index_count": index_count,
        "collider_count": collider_count,
        "total_bytes": total_bytes,
        "checksum": checksum,
        "flags": flags,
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


def main(argv):
    parser = argparse.ArgumentParser(
        description="Gera/valida chunk de teste da MGEPS2 (.mgck)"
    )
    parser.add_argument("path", help="arquivo de saida (ou de entrada com --check)")
    parser.add_argument(
        "--check",
        action="store_true",
        help="valida o arquivo existente (magic, versao, tamanhos, checksum)",
    )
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

    if args.check:
        try:
            with open(args.path, "rb") as handle:
                data = handle.read()
        except OSError as error:
            print("erro: nao consegui ler %s: %s" % (args.path, error), file=sys.stderr)
            return 1
        try:
            info = parse_and_validate(data)
        except ChunkError as error:
            print("check FALHOU em %s: %s" % (args.path, error), file=sys.stderr)
            return 1
        print("check ok: %s" % args.path)
        print_budget_report(info)
        return 0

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
