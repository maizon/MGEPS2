#!/usr/bin/env python3
"""Ferramenta host de textura da MGEPS2 (so stdlib, codigo original).

Converte imagem PPM binario (P6) ou PGM binario (P5) para o formato
proprio .mgtx, nos formatos de pixel que o GS do PS2 usa para textura
indexada (4bpp com CLUT de 16 cores, 8bpp com CLUT de 256 cores) ou
RGBA32 direto. Modo --check valida um .mgtx existente (magic,
tamanhos, checksum FNV-1a e indices dentro da paleta). Modo --report
mostra os bytes de VRAM de cada formato e o erro de quantizacao.

Layout .mgtx (little-endian, header de 32 bytes):
  0  4s  magic "MGTX"
  4  H   versao (1)
  6  H   tamanho do header (32)
  8  I   largura em pixels
  12 I   altura em pixels
  16 I   formato: 0 = 4bpp, 1 = 8bpp, 2 = rgba32
  20 I   palette_count (0 no rgba32; 1..16 no 4bpp; 1..256 no 8bpp)
  24 I   total_bytes do arquivo inteiro
  28 I   checksum FNV-1a de tudo, com este campo zerado no calculo
  32 ..  paleta (palette_count entradas RGBA de 4 bytes, alfa = 255),
         depois os pixels, linha a linha, de cima para baixo:
         - 4bpp: 2 pixels por byte, o primeiro no nibble baixo e o
           segundo no nibble alto; se largura*altura for impar, o
           ultimo nibble alto e preenchimento e vale 0;
         - 8bpp: 1 byte de indice de paleta por pixel;
         - rgba32: 4 bytes RGBA por pixel (alfa = 255).

Decisoes documentadas:
- Largura e altura PRECISAM ser potencia de 2 (1..1024). O GS
  endereca textura por deslocamento de bits e o wrap/repeat so e
  limpo assim; a ferramenta rejeita dimensao fora disso em vez de
  redimensionar ou preencher (o que distorceria o UV em silencio).
  Quem tiver imagem NPOT deve recortar/preencher antes, de proposito.
- A entrada PNM precisa ter maxval 255 (1 byte por amostra). Outro
  maxval e rejeitado, sem reescala silenciosa.
- A imagem de entrada e opaca (PPM/PGM nao tem alfa): todo alfa
  gravado vale 255. Transparencia fica para uma versao futura.
- Quantizacao deterministica: se as cores unicas cabem na paleta,
  a paleta e exatamente essas cores (erro zero). Senao, monta um
  histograma de cores reduzidas (5 bits por canal, cor media de
  cada balde), escolhe a paleta entre os baldes mais frequentes
  espalhando as cores (semente = balde mais frequente; cada proxima
  cor maximiza a distancia minima as ja escolhidas) e atribui cada
  pixel a cor de paleta mais proxima (distancia euclidiana RGB,
  empate para o menor indice). Mesma entrada, mesmo arquivo.
- Erro de quantizacao = distancia euclidiana RGB entre o pixel
  original e a cor de paleta atribuida (0 = identico; maximo
  teorico ~441,67). O relatorio traz media e maximo.
- Bytes de VRAM = dados de pixel + paleta (CLUT), sem o header do
  arquivo (que nao vai para a VRAM). A coluna "com mipmaps" soma a
  cadeia completa (+1/3, arredondado para cima) como estimativa.

Uso:
  python3 tools/texture_tool.py entrada.ppm saida.mgtx --format 8bpp
  python3 tools/texture_tool.py entrada.pgm saida.mgtx --format 4bpp
  python3 tools/texture_tool.py entrada.ppm saida.mgtx --format rgba32
  python3 tools/texture_tool.py --check textura.mgtx
  python3 tools/texture_tool.py --report entrada.ppm
  python3 tools/texture_tool.py --report textura.mgtx

--report sobre PPM/PGM calcula VRAM e erro dos tres formatos a
partir do original. Sobre .mgtx nao ha original para comparar, entao
o erro sai como "n/a" e a VRAM dos formatos nao gravados assume
paleta cheia (16/256 cores); a do formato gravado e exata.
"""

import argparse
import math
import struct
import sys
from collections import Counter

MAGIC = b"MGTX"
FORMAT_VERSION = 1
HEADER_BYTES = 32
MAX_DIMENSION = 1024
VRAM_TOTAL = 4 * 1024 * 1024

FORMAT_CODES = {"4bpp": 0, "8bpp": 1, "rgba32": 2}
FORMAT_NAMES = {code: name for name, code in FORMAT_CODES.items()}
PALETTE_LIMITS = {"4bpp": 16, "8bpp": 256, "rgba32": 0}

HEADER_STRUCT = struct.Struct("<4sHHIIIIII")
assert HEADER_STRUCT.size == HEADER_BYTES, HEADER_STRUCT.size


class TextureError(Exception):
    pass


def fnv1a(data):
    """FNV-1a 32 bits, mesmo algoritmo do chunk_tool.py / C."""
    hash_value = 2166136261
    for byte in data:
        hash_value ^= byte
        hash_value = (hash_value * 16777619) & 0xFFFFFFFF
    return hash_value


def is_power_of_two(value):
    return value > 0 and (value & (value - 1)) == 0


def validate_dimensions(width, height):
    for label, value in (("largura", width), ("altura", height)):
        if value <= 0 or value > MAX_DIMENSION:
            raise TextureError(
                "%s fora da faixa 1..%d: %d" % (label, MAX_DIMENSION, value))
        if not is_power_of_two(value):
            raise TextureError(
                "%s nao e potencia de 2: %d (o GS prefere potencia de 2; "
                "recorte ou preencha a imagem antes)" % (label, value))


# ---------------------------------------------------------------- PNM

def _next_token(data, pos):
    """Le um token do cabecalho PNM pulando espacos e comentarios '#'."""
    size = len(data)
    while pos < size:
        byte = data[pos:pos + 1]
        if byte == b"#":
            while pos < size and data[pos:pos + 1] not in (b"\n", b"\r"):
                pos += 1
        elif byte in b" \t\r\n":
            pos += 1
        else:
            break
    start = pos
    while pos < size and data[pos:pos + 1] not in b" \t\r\n#":
        pos += 1
    if start == pos:
        raise TextureError("cabecalho PNM incompleto (truncado)")
    return data[start:pos], pos


def parse_pnm(data):
    """Le PPM P6 / PGM P5 binario. Devolve (largura, altura, pixels).

    pixels e uma lista de tuplas (r, g, b); no PGM o cinza vira
    (g, g, g). Erro de formato = TextureError com mensagem clara.
    """
    if len(data) < 2 or data[:2] not in (b"P6", b"P5"):
        raise TextureError(
            "magic errado: %r (esperado b'P6' PPM ou b'P5' PGM)"
            % data[:2])
    channels = 3 if data[:2] == b"P6" else 1
    pos = 2
    fields = []
    for _ in range(3):
        token, pos = _next_token(data, pos)
        try:
            fields.append(int(token))
        except ValueError:
            raise TextureError(
                "campo nao numerico no cabecalho PNM: %r" % token)
    width, height, maxval = fields
    validate_dimensions(width, height)
    if maxval != 255:
        raise TextureError(
            "maxval nao suportado: %d (so 255, 1 byte por amostra)" % maxval)
    # Pela especificacao PNM, um unico byte de espaco separa o
    # cabecalho do raster binario.
    if pos >= len(data) or data[pos:pos + 1] not in b" \t\r\n":
        raise TextureError("falta o separador antes do raster PNM")
    raster = data[pos + 1:]
    expected = width * height * channels
    if len(raster) < expected:
        raise TextureError(
            "raster truncado: %d bytes, esperado %d (%dx%dx%d)"
            % (len(raster), expected, width, height, channels))
    if len(raster) > expected:
        raise TextureError(
            "lixo depois do raster: %d bytes, esperado %d"
            % (len(raster), expected))
    if channels == 3:
        pixels = [(raster[i], raster[i + 1], raster[i + 2])
                  for i in range(0, expected, 3)]
    else:
        pixels = [(gray, gray, gray) for gray in raster]
    return width, height, pixels


# ---------------------------------------------------------- quantizacao

def _nearest_index(color, palette, cache):
    index = cache.get(color)
    if index is not None:
        return index
    best_index = 0
    best_dist = None
    for i, entry in enumerate(palette):
        dist = ((color[0] - entry[0]) ** 2
                + (color[1] - entry[1]) ** 2
                + (color[2] - entry[2]) ** 2)
        if best_dist is None or dist < best_dist:
            best_dist = dist
            best_index = i
    cache[color] = best_index
    return best_index


def _choose_palette(pixels, palette_size):
    """Paleta deterministica por histograma de cores reduzidas."""
    counts = Counter(pixels)
    if len(counts) <= palette_size:
        # Cabe tudo: paleta exata, erro zero. Ordem estavel:
        # frequencia decrescente, desempate pela cor crescente.
        return [color for color, _n in
                sorted(counts.items(), key=lambda kv: (-kv[1], kv[0]))]

    # Histograma reduzido: 5 bits por canal; cada balde guarda a
    # contagem e a soma das cores originais (media = representante).
    buckets = {}
    for color, count in counts.items():
        key = (color[0] >> 3, color[1] >> 3, color[2] >> 3)
        bucket = buckets.get(key)
        if bucket is None:
            bucket = buckets[key] = [0, 0, 0, 0]
        bucket[0] += count
        bucket[1] += color[0] * count
        bucket[2] += color[1] * count
        bucket[3] += color[2] * count
    representatives = []
    for key, (count, sum_r, sum_g, sum_b) in buckets.items():
        average = ((sum_r + count // 2) // count,
                   (sum_g + count // 2) // count,
                   (sum_b + count // 2) // count)
        representatives.append((key, count, average))
    # Candidatos: os baldes mais frequentes (desempate pela chave).
    representatives.sort(key=lambda item: (-item[1], item[0]))
    if len(representatives) <= palette_size:
        return [average for _key, _count, average in representatives]
    candidates = representatives[:1024]

    # Semente = balde mais frequente; depois, espalha: cada proxima
    # cor e o candidato com maior distancia minima as ja escolhidas
    # (desempate: maior frequencia, depois menor chave reduzida).
    chosen = [candidates[0]]
    remaining = candidates[1:]
    min_dist = {}
    for item in remaining:
        color, seed = item[2], chosen[0][2]
        min_dist[item[0]] = sum((color[c] - seed[c]) ** 2 for c in range(3))
    while len(chosen) < palette_size and remaining:
        best = max(remaining,
                   key=lambda item: (min_dist[item[0]], item[1],
                                     tuple(-v for v in item[0])))
        chosen.append(best)
        remaining.remove(best)
        for item in remaining:
            color, picked = item[2], best[2]
            dist = sum((color[c] - picked[c]) ** 2 for c in range(3))
            if dist < min_dist[item[0]]:
                min_dist[item[0]] = dist
    return [average for _key, _count, average in chosen]


def quantize(pixels, palette_size):
    """Quantiza para palette_size cores.

    Devolve (paleta, indices, erro_medio, erro_maximo), com o erro
    em distancia euclidiana RGB por pixel.
    """
    palette = _choose_palette(pixels, palette_size)
    cache = {}
    indices = []
    total_error = 0.0
    max_error = 0.0
    for color in pixels:
        index = _nearest_index(color, palette, cache)
        indices.append(index)
        entry = palette[index]
        error = math.sqrt((color[0] - entry[0]) ** 2
                          + (color[1] - entry[1]) ** 2
                          + (color[2] - entry[2]) ** 2)
        total_error += error
        if error > max_error:
            max_error = error
    mean_error = total_error / len(pixels) if pixels else 0.0
    return palette, indices, mean_error, max_error


# ------------------------------------------------------------- .mgtx

def pixel_data_bytes(width, height, format_name):
    count = width * height
    if format_name == "4bpp":
        return (count + 1) // 2
    if format_name == "8bpp":
        return count
    return count * 4


def vram_bytes(width, height, format_name, palette_count):
    """VRAM da textura: pixels + CLUT (sem o header do arquivo)."""
    return (pixel_data_bytes(width, height, format_name)
            + palette_count * 4)


def vram_bytes_with_mipmaps(width, height, format_name, palette_count):
    base = vram_bytes(width, height, format_name, palette_count)
    return (base * 4 + 2) // 3  # teto de base * 4/3


def encode_mgtx(width, height, format_name, pixels):
    """Monta o .mgtx inteiro em memoria. Devolve (bytes, info)."""
    validate_dimensions(width, height)
    if format_name not in FORMAT_CODES:
        raise TextureError("formato desconhecido: %r" % format_name)
    if len(pixels) != width * height:
        raise TextureError(
            "pixels=%d nao bate com %dx%d" % (len(pixels), width, height))

    palette = []
    indices = []
    mean_error = 0.0
    max_error = 0.0
    if format_name == "rgba32":
        pixel_data = bytearray()
        for r, g, b in pixels:
            pixel_data += bytes((r, g, b, 255))
    else:
        palette, indices, mean_error, max_error = quantize(
            pixels, PALETTE_LIMITS[format_name])
        if format_name == "8bpp":
            pixel_data = bytes(indices)
        else:
            packed = bytearray()
            for i in range(0, len(indices), 2):
                low = indices[i]
                high = indices[i + 1] if i + 1 < len(indices) else 0
                packed.append(low | (high << 4))
            pixel_data = bytes(packed)

    total = HEADER_BYTES + len(palette) * 4 + len(pixel_data)
    out = bytearray()
    out += HEADER_STRUCT.pack(
        MAGIC, FORMAT_VERSION, HEADER_BYTES, width, height,
        FORMAT_CODES[format_name], len(palette), total,
        0)  # checksum: entra zerado no calculo
    for r, g, b in palette:
        out += bytes((r, g, b, 255))
    out += pixel_data
    assert len(out) == total
    checksum = fnv1a(out)
    struct.pack_into("<I", out, 28, checksum)
    info = {
        "width": width,
        "height": height,
        "format": format_name,
        "palette": palette,
        "palette_count": len(palette),
        "indices": indices,
        "total_bytes": total,
        "checksum": checksum,
        "mean_error": mean_error,
        "max_error": max_error,
        "vram_bytes": vram_bytes(width, height, format_name, len(palette)),
    }
    return bytes(out), info


def parse_and_validate(data):
    """Valida um .mgtx e devolve dict com header, paleta e pixels.

    pixels sai decodificado como lista de (r, g, b). Erro = TextureError.
    """
    if len(data) < HEADER_BYTES:
        raise TextureError(
            "arquivo menor que o header (%d bytes)" % len(data))
    (magic, version, header_bytes, width, height, format_code,
     palette_count, total_bytes, checksum) = HEADER_STRUCT.unpack_from(data, 0)
    if magic != MAGIC:
        raise TextureError("magic errado: %r (esperado %r)" % (magic, MAGIC))
    if version != FORMAT_VERSION or header_bytes != HEADER_BYTES:
        raise TextureError(
            "versao/header nao suportado: versao=%d header=%d"
            % (version, header_bytes))
    validate_dimensions(width, height)
    if format_code not in FORMAT_NAMES:
        raise TextureError("codigo de formato desconhecido: %d" % format_code)
    format_name = FORMAT_NAMES[format_code]
    limit = PALETTE_LIMITS[format_name]
    if format_name == "rgba32" and palette_count != 0:
        raise TextureError(
            "rgba32 com palette_count=%d (esperado 0)" % palette_count)
    if format_name != "rgba32" and not 1 <= palette_count <= limit:
        raise TextureError(
            "palette_count=%d fora da faixa 1..%d do %s"
            % (palette_count, limit, format_name))
    expected = (HEADER_BYTES + palette_count * 4
                + pixel_data_bytes(width, height, format_name))
    if total_bytes != expected:
        raise TextureError(
            "total_bytes=%d nao bate com as secoes (%d)"
            % (total_bytes, expected))
    if len(data) < total_bytes:
        raise TextureError(
            "arquivo truncado: %d bytes, declarado %d"
            % (len(data), total_bytes))
    if len(data) > total_bytes:
        raise TextureError(
            "lixo depois da textura: %d bytes, declarado %d"
            % (len(data), total_bytes))
    zeroed = bytearray(data)
    zeroed[28:32] = b"\x00\x00\x00\x00"
    real_checksum = fnv1a(zeroed)
    if real_checksum != checksum:
        raise TextureError(
            "checksum nao bate: gravado 0x%08X, calculado 0x%08X"
            % (checksum, real_checksum))

    palette = []
    offset = HEADER_BYTES
    for i in range(palette_count):
        r, g, b, a = data[offset + i * 4:offset + i * 4 + 4]
        if a != 255:
            raise TextureError(
                "paleta[%d] com alfa=%d (versao 1 e opaca, alfa=255)"
                % (i, a))
        palette.append((r, g, b))
    offset += palette_count * 4
    pixel_data = data[offset:]

    indices = []
    pixels = []
    count = width * height
    if format_name == "rgba32":
        for i in range(count):
            r, g, b, a = pixel_data[i * 4:i * 4 + 4]
            if a != 255:
                raise TextureError(
                    "pixel %d com alfa=%d (versao 1 e opaca, alfa=255)"
                    % (i, a))
            pixels.append((r, g, b))
    elif format_name == "8bpp":
        indices = list(pixel_data)
        for i, index in enumerate(indices):
            if index >= palette_count:
                raise TextureError(
                    "indice %d fora da paleta: %d >= %d cores"
                    % (i, index, palette_count))
        pixels = [palette[index] for index in indices]
    else:  # 4bpp
        for byte in pixel_data:
            indices.append(byte & 0x0F)
            indices.append(byte >> 4)
        if count % 2 == 1:
            if indices[-1] != 0:
                raise TextureError(
                    "nibble de preenchimento do 4bpp nao e 0: %d"
                    % indices[-1])
            indices.pop()
        for i, index in enumerate(indices):
            if index >= palette_count:
                raise TextureError(
                    "indice %d fora da paleta: %d >= %d cores"
                    % (i, index, palette_count))
        pixels = [palette[index] for index in indices]

    return {
        "width": width,
        "height": height,
        "format": format_name,
        "palette": palette,
        "palette_count": palette_count,
        "indices": indices,
        "pixels": pixels,
        "total_bytes": total_bytes,
        "checksum": checksum,
        "vram_bytes": vram_bytes(width, height, format_name, palette_count),
    }


# -------------------------------------------------------------- relatorio

def print_texture_summary(info):
    print(
        "textura %dx%d %s paleta=%d cores checksum=0x%08X"
        % (info["width"], info["height"], info["format"],
           info["palette_count"], info["checksum"]))
    print("  arquivo  : %d bytes (header %d + paleta %d + pixels %d)"
          % (info["total_bytes"], HEADER_BYTES, info["palette_count"] * 4,
             pixel_data_bytes(info["width"], info["height"], info["format"])))
    print("  VRAM     : %d bytes (%.3f%% da VRAM de 4 MB); com mipmaps %d bytes"
          % (info["vram_bytes"], 100.0 * info["vram_bytes"] / VRAM_TOTAL,
             vram_bytes_with_mipmaps(info["width"], info["height"],
                                     info["format"], info["palette_count"])))
    if "mean_error" in info:
        print("  erro de quantizacao: medio %.3f, maximo %.3f "
              "(distancia RGB por pixel)"
              % (info["mean_error"], info["max_error"]))


def print_report_from_pixels(width, height, pixels, source):
    print("report: %s" % source)
    print("imagem %dx%d, %d cores unicas" % (width, height, len(set(pixels))))
    print("  %-7s %10s %14s %8s %12s %12s"
          % ("formato", "VRAM", "VRAM+mipmaps", "paleta",
             "erro medio", "erro maximo"))
    for format_name in ("4bpp", "8bpp", "rgba32"):
        if format_name == "rgba32":
            palette_count, mean_error, max_error = 0, 0.0, 0.0
        else:
            palette, _indices, mean_error, max_error = quantize(
                pixels, PALETTE_LIMITS[format_name])
            palette_count = len(palette)
        print("  %-7s %7d B %11d B %8d %12.3f %12.3f"
              % (format_name,
                 vram_bytes(width, height, format_name, palette_count),
                 vram_bytes_with_mipmaps(width, height, format_name,
                                         palette_count),
                 palette_count, mean_error, max_error))


def print_report_from_mgtx(info, source):
    print("report: %s" % source)
    print_texture_summary(info)
    print("  VRAM por formato (paleta cheia nos nao gravados; "
          "erro n/a sem o original):")
    for format_name in ("4bpp", "8bpp", "rgba32"):
        if format_name == info["format"]:
            palette_count = info["palette_count"]
            note = "gravado"
        else:
            palette_count = PALETTE_LIMITS[format_name]
            note = "estimado"
        print("  %-7s %7d B (com mipmaps %d B, paleta %d, %s)"
              % (format_name,
                 vram_bytes(info["width"], info["height"],
                            format_name, palette_count),
                 vram_bytes_with_mipmaps(info["width"], info["height"],
                                         format_name, palette_count),
                 palette_count, note))


# ------------------------------------------------------------------- CLI

def main(argv):
    parser = argparse.ArgumentParser(
        description="Converte PPM/PGM para textura .mgtx da MGEPS2 "
                    "(4bpp/8bpp/rgba32), valida e relata VRAM/erro")
    parser.add_argument(
        "paths", nargs="*",
        help="conversao: ENTRADA.ppm SAIDA.mgtx; com --check/--report: "
             "um arquivo so")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument(
        "--check", action="store_true",
        help="valida um .mgtx existente (magic, tamanhos, checksum, "
             "indices dentro da paleta)")
    modes.add_argument(
        "--report", action="store_true",
        help="VRAM por formato e erro de quantizacao (PPM/PGM calcula "
             "do original; .mgtx estima os outros formatos)")
    parser.add_argument(
        "--format", choices=sorted(FORMAT_CODES), default="8bpp",
        help="formato de pixel da conversao (padrao %(default)s)")
    args = parser.parse_args(argv)

    if args.check or args.report:
        if len(args.paths) != 1:
            parser.error("--%s pede exatamente um arquivo"
                         % ("check" if args.check else "report"))
        path = args.paths[0]
        try:
            with open(path, "rb") as handle:
                data = handle.read()
        except OSError as error:
            print("erro: nao consegui ler %s: %s" % (path, error),
                  file=sys.stderr)
            return 1
        try:
            if args.check:
                info = parse_and_validate(data)
                print("check ok: %s" % path)
                print_texture_summary(info)
                return 0
            if data.startswith(MAGIC):
                print_report_from_mgtx(parse_and_validate(data), path)
            else:
                width, height, pixels = parse_pnm(data)
                print_report_from_pixels(width, height, pixels, path)
            return 0
        except TextureError as error:
            mode = "check" if args.check else "report"
            print("%s FALHOU em %s: %s" % (mode, path, error),
                  file=sys.stderr)
            return 1

    if len(args.paths) != 2:
        parser.error("conversao pede ENTRADA.ppm SAIDA.mgtx "
                     "(ou um arquivo com --check/--report)")
    source_path, output_path = args.paths
    try:
        with open(source_path, "rb") as handle:
            width, height, pixels = parse_pnm(handle.read())
        data, info = encode_mgtx(width, height, args.format, pixels)
    except OSError as error:
        print("erro: nao consegui ler %s: %s" % (source_path, error),
              file=sys.stderr)
        return 1
    except TextureError as error:
        print("erro: %s: %s" % (source_path, error), file=sys.stderr)
        return 1
    # Autochecagem: o que a ferramenta gera, ela mesma valida.
    parse_and_validate(data)
    try:
        with open(output_path, "wb") as handle:
            handle.write(data)
    except OSError as error:
        print("erro: nao consegui gravar %s: %s" % (output_path, error),
              file=sys.stderr)
        return 1
    print("gerado: %s (de %s)" % (output_path, source_path))
    print_texture_summary(info)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
