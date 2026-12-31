#!/usr/bin/env python3
"""Monta uma ISO9660 de boot PS2 para a MGEPS2 (somente stdlib).

Uso:
    python3 tools/make_iso.py <elf> <saida.iso> [--vmode NTSC|PAL]
                               [--media cd|dvd] [--strict-opl]

OPL (Open PS2 Loader) -- regra de TODAS as builds:
  * Nome do arquivo: MGES_001.00.<TITULO>.iso, no maximo 32
    caracteres no total (ex.: MGES_001.00.MGEPS2_0056.iso).
    Nomes longos tipo MGEPS2-0056-...-decimado.iso (39 chars)
    podem nao listar no OPL.
  * Pasta pela midia/tamanho: imagem < 700 MiB vai na pasta CD
    do OPL; > 700 MiB vai na pasta DVD. Nossa ISO tem ~4 MB,
    entao e CD -- colocar na pasta DVD pode nao reconhecer.
  * --media dvd forca imagem DVD de verdade: preenche (padding
    de zeros, volume ISO9660 incluido) ate passar de 700 MiB,
    para quem quer usar a pasta DVD mesmo assim. Gera arquivo
    de ~700 MB; o padrao continua CD (~4 MB, pasta CD).
  * --strict-opl faz a ferramenta recusar nome fora do padrao.

A imagem contem apenas dois arquivos na raiz:

    SYSTEM.CNF;1    gerado aqui, aponta BOOT2 para o executavel
    MGES_001.00;1   o ELF passado por argumento, renomeado no disco

Layout (setores logicos de 2048 bytes, ISO9660 / ECMA-119):

    0-15   area de sistema (zeros)
    16     Primary Volume Descriptor (PVD)
    17     Volume Descriptor Set Terminator
    18     path table tipo L (little-endian)
    19     path table tipo M (big-endian)
    20     diretorio raiz (., .., MGES_001.00;1, SYSTEM.CNF;1)
    21     dados do SYSTEM.CNF
    22..   dados do executavel

Determinismo: nenhuma data vem do relogio. Todas as datas gravadas
sao a constante FIXED_DATE abaixo, entao o mesmo ELF com o mesmo
--vmode gera sempre exatamente os mesmos bytes.

Honestidade: isto gera uma ISO9660 estruturalmente correta (conferida
por tests/test_make_iso.py, que rele e parseia a imagem por conta
propria). Boot em PCSX2/ARMSX2/OPL/PS2 real ainda NAO foi provado;
ver docs/ISO_BOOT.md.
"""

import argparse
import re
import struct
import sys
from pathlib import Path

SECTOR = 2048

# Data fixa gravada em todos os campos de data (determinismo).
# Formato ISO9660 de 17 bytes: AAAAMMDDHHMMSScc + fuso (0 = GMT).
FIXED_DATE_17 = b"2026123000000000\x00"
# Mesma data no formato curto de 7 bytes dos registros de diretorio:
# ano-1900, mes, dia, hora, minuto, segundo, fuso (0 = GMT).
FIXED_DATE_7 = bytes([2026 - 1900, 12, 30, 0, 0, 0, 0])
# Expiracao "nao especificada": digitos '0' + fuso 0 (ECMA-119).
UNSPECIFIED_DATE_17 = b"0000000000000000\x00"

VOLUME_ID = "MGEPS2"
SYSTEM_ID = "PLAYSTATION"
PUBLISHER_ID = "MAIZON"
PREPARER_ID = "MGEPS2 MAKE_ISO"
APPLICATION_ID = "MGEPS2"

EXEC_NAME = "MGES_001.00;1"
CNF_NAME = "SYSTEM.CNF;1"
GAME_ID = "MGES_001.00"

# OPL: imagem abaixo de 700 MiB e midia CD (pasta CD); acima, DVD
# (pasta DVD). Ver docs/ISO_BOOT.md.
OPL_CD_MAX_BYTES = 700 * 1024 * 1024
OPL_DVD_MIN_SECTORS = OPL_CD_MAX_BYTES // SECTOR + 1
OPL_NAME_MAX = 32
_OPL_NAME_RE = re.compile(r"^MGES_001\.00\.[A-Za-z0-9_]+\.iso$")


def opl_folder(size_bytes):
    """Pasta do OPL para uma imagem deste tamanho: 'CD' ou 'DVD'."""
    return "CD" if size_bytes < OPL_CD_MAX_BYTES else "DVD"


def opl_name_problems(filename):
    """Problemas do nome do arquivo p/ o OPL listar a imagem.

    Padrao aceito (inclusive OPL antigo): MGES_001.00.<TITULO>.iso
    com no maximo 32 caracteres no total.
    """
    problems = []
    if len(filename) > OPL_NAME_MAX:
        problems.append("nome com %d caracteres (maximo %d no OPL)"
                        % (len(filename), OPL_NAME_MAX))
    if not _OPL_NAME_RE.match(filename):
        problems.append("nome fora do padrao MGES_001.00.<TITULO>.iso")
    return problems

# Setores fixos do layout acima.
SECTOR_PVD = 16
SECTOR_TERMINATOR = 17
SECTOR_PATH_L = 18
SECTOR_PATH_M = 19
SECTOR_ROOT = 20
SECTOR_CNF = 21
SECTOR_EXEC = 22

ELF_MAGIC = b"\x7fELF"


def both16(value):
    """Inteiro de 16 bits nos dois endians (little depois big)."""
    return struct.pack("<H", value) + struct.pack(">H", value)


def both32(value):
    """Inteiro de 32 bits nos dois endians (little depois big)."""
    return struct.pack("<I", value) + struct.pack(">I", value)


def text_field(text, size):
    """Campo de texto ISO9660: ASCII alinhado a esquerda, espacos a direita."""
    raw = text.encode("ascii")
    if len(raw) > size:
        raise ValueError("texto %r nao cabe em %d bytes" % (text, size))
    return raw.ljust(size, b" ")


def directory_record(extent, data_length, flags, file_id):
    """Um registro de diretorio ISO9660 (sem area de sistema)."""
    record = bytearray()
    record.append(0)                     # comprimento do registro (preenchido no fim)
    record.append(0)                     # comprimento do atributo estendido
    record += both32(extent)             # localizacao dos dados
    record += both32(data_length)        # tamanho dos dados
    record += FIXED_DATE_7               # data de gravacao
    record.append(flags)                 # 2 = diretorio, 0 = arquivo
    record.append(0)                     # unidade de arquivo (sem interleave)
    record.append(0)                     # gap de interleave
    record += both16(1)                  # numero de sequencia do volume
    record.append(len(file_id))          # comprimento do identificador
    record += file_id
    if len(file_id) % 2 == 0:            # padding p/ identificador par
        record.append(0)
    record[0] = len(record)
    return bytes(record)


def _pack_records(records):
    """Empacota registros sem cruzar fronteira de setor (ECMA-119)."""
    out = bytearray()
    for rec in records:
        room = SECTOR - (len(out) % SECTOR)
        if len(rec) > room:
            out += b"\x00" * room
        out += rec
    return bytes(out).ljust(
        ((len(out) + SECTOR - 1) // SECTOR) * SECTOR, b"\x00")


def root_directory(cnf_length, exec_length, extras=(),
                   sector_cnf=SECTOR_CNF, sector_exec=SECTOR_EXEC,
                   root_sectors=1):
    """Diretorio raiz (1+ setores): ., .., arquivos e extras."""
    entries = [(sector_exec, exec_length, EXEC_NAME),
               (sector_cnf, cnf_length, CNF_NAME)]
    entries += [(extent, length, name) for extent, length, name in extras]
    entries.sort(key=lambda e: e[2])
    records = ([directory_record(SECTOR_ROOT, root_sectors * SECTOR,
                                 2, b"\x00"),
                directory_record(SECTOR_ROOT, root_sectors * SECTOR,
                                 2, b"\x01")] +
               [directory_record(extent, length, 0,
                                 name.encode("ascii"))
                for extent, length, name in entries])
    packed = _pack_records(records)
    if len(packed) != root_sectors * SECTOR:
        raise ValueError("diretorio raiz: setores calculados errados")
    return packed


def path_table(big_endian):
    """Path table com um unico diretorio (a raiz, pai de si mesma)."""
    fmt = ">" if big_endian else "<"
    table = bytearray()
    table.append(1)                                  # len do identificador
    table.append(0)                                  # atributo estendido
    table += struct.pack(fmt + "I", SECTOR_ROOT)     # extent da raiz
    table += struct.pack(fmt + "H", 1)               # indice do pai (a raiz)
    table.append(0)                                  # identificador da raiz
    table.append(0)                                  # padding (len impar)
    return bytes(table)


def primary_volume_descriptor(total_sectors, path_table_size,
                              root_sectors=1):
    """Setor 16: Primary Volume Descriptor completo."""
    pvd = bytearray(SECTOR)
    pvd[0] = 1                                       # tipo: primario
    pvd[1:6] = b"CD001"                              # identificador padrao
    pvd[6] = 1                                       # versao do descritor
    # pvd[7] nao usado = 0
    pvd[8:40] = text_field(SYSTEM_ID, 32)            # system identifier
    pvd[40:72] = text_field(VOLUME_ID, 32)           # volume identifier
    # pvd[72:80] nao usados = 0
    pvd[80:88] = both32(total_sectors)               # volume space size
    # pvd[88:120] escape sequences nao usadas = 0
    pvd[120:124] = both16(1)                         # volume set size
    pvd[124:128] = both16(1)                         # volume sequence number
    pvd[128:132] = both16(SECTOR)                    # logical block size
    pvd[132:140] = both32(path_table_size)           # path table size
    pvd[140:144] = struct.pack("<I", SECTOR_PATH_L)  # path table L
    pvd[144:148] = struct.pack("<I", 0)              # path table L opcional
    pvd[148:152] = struct.pack(">I", SECTOR_PATH_M)  # path table M
    pvd[152:156] = struct.pack(">I", 0)              # path table M opcional
    root_record = directory_record(SECTOR_ROOT,
                                   root_sectors * SECTOR, 2, b"\x00")
    pvd[156:156 + len(root_record)] = root_record    # registro da raiz
    pvd[190:318] = text_field("", 128)               # volume set identifier
    pvd[318:446] = text_field(PUBLISHER_ID, 128)     # publisher identifier
    pvd[446:574] = text_field(PREPARER_ID, 128)      # data preparer identifier
    pvd[574:702] = text_field(APPLICATION_ID, 128)   # application identifier
    pvd[702:739] = text_field("", 37)                # copyright file identifier
    pvd[739:776] = text_field("", 37)                # abstract file identifier
    pvd[776:813] = text_field("", 37)                # bibliographic file id
    pvd[813:830] = FIXED_DATE_17                     # criacao
    pvd[830:847] = FIXED_DATE_17                     # modificacao
    pvd[847:864] = UNSPECIFIED_DATE_17               # expiracao (nao especificada)
    pvd[864:881] = FIXED_DATE_17                     # efetiva
    pvd[881] = 1                                     # file structure version
    # pvd[882] reservado = 0; application use (883:1395) e reservado
    # (1395:2048) ficam zerados.
    return bytes(pvd)


def volume_terminator():
    """Setor 17: Volume Descriptor Set Terminator."""
    term = bytearray(SECTOR)
    term[0] = 255
    term[1:6] = b"CD001"
    term[6] = 1
    return bytes(term)


def system_cnf(vmode):
    """Conteudo exato do SYSTEM.CNF (CRLF, como o PS2 espera)."""
    return ("BOOT2 = cdrom0:\\MGES_001.00;1\r\n"
            "VER = 1.00\r\n"
            "VMODE = %s\r\n" % vmode).encode("ascii")


def build_iso(elf_bytes, vmode="NTSC", extras=(), min_total_sectors=0):
    """Devolve os bytes completos da ISO para o ELF dado.

    extras: lista de (nome_no_disco, bytes), ex. AUDSRV.IRX;1,
    gravados depois do executavel.
    min_total_sectors: preenche o fim do volume com setores zerados
    ate este total (midia DVD do OPL usa OPL_DVD_MIN_SECTORS); o
    volume space size do PVD acompanha o tamanho final.
    """
    if not elf_bytes.startswith(ELF_MAGIC):
        raise ValueError(
            "arquivo de entrada nao e um ELF (magic \\x7fELF ausente); "
            "passe o executavel compilado, ex.: build/mgeps2.elf")
    if len(elf_bytes) >= 2 ** 32:
        raise ValueError("ELF grande demais para um extent ISO9660 (>= 4 GiB)")

    cnf = system_cnf(vmode)
    exec_sectors = (len(elf_bytes) + SECTOR - 1) // SECTOR
    # Tamanho da raiz depende so dos nomes (streaming: 64 chunks).
    names = [EXEC_NAME, CNF_NAME] + [n for n, _ in extras]
    probe = [directory_record(0, 0, 2, b"\x00"),
             directory_record(0, 0, 2, b"\x01")] + [
        directory_record(0, 0, 0, n.encode("ascii"))
        for n in sorted(names)]
    root_sectors = len(_pack_records(probe)) // SECTOR
    sector_cnf = SECTOR_ROOT + root_sectors
    sector_exec = sector_cnf + 1
    extra_entries = []
    cursor = sector_exec + exec_sectors
    for name, data in extras:
        extra_entries.append((cursor, len(data), name))
        cursor += (len(data) + SECTOR - 1) // SECTOR
    total_sectors = max(cursor, min_total_sectors)
    table = path_table(big_endian=False)

    sectors = []
    sectors.append(b"\x00" * (SECTOR_PVD * SECTOR))          # 0-15 sistema
    sectors.append(primary_volume_descriptor(total_sectors,
                                             len(table), root_sectors))
    sectors.append(volume_terminator())                      # 17
    sectors.append(table.ljust(SECTOR, b"\x00"))             # 18 path L
    sectors.append(path_table(big_endian=True)
                   .ljust(SECTOR, b"\x00"))                  # 19 path M
    sectors.append(root_directory(len(cnf), len(elf_bytes),
                                  extra_entries, sector_cnf,
                                  sector_exec, root_sectors))
    sectors.append(cnf.ljust(SECTOR, b"\x00"))               # 21 SYSTEM.CNF
    sectors.append(elf_bytes.ljust(exec_sectors * SECTOR, b"\x00"))
    for _name, data in extras:
        n = (len(data) + SECTOR - 1) // SECTOR
        sectors.append(data.ljust(n * SECTOR, b"\x00"))
    if total_sectors > cursor:              # padding de midia (DVD)
        sectors.append(b"\x00" * ((total_sectors - cursor) * SECTOR))
    iso = b"".join(sectors)
    assert len(iso) == total_sectors * SECTOR
    return iso


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Monta ISO9660 de boot PS2 da MGEPS2 (stdlib, "
                    "deterministica). Ver docs/ISO_BOOT.md.")
    parser.add_argument("elf", help="executavel ELF de entrada "
                                    "(ex.: build/mgeps2.elf)")
    parser.add_argument("saida", help="arquivo .iso de saida")
    parser.add_argument("--vmode", choices=["NTSC", "PAL"], default="NTSC",
                        help="VMODE gravado no SYSTEM.CNF (padrao: NTSC)")
    parser.add_argument("--extra", action="append", default=[],
                        metavar="NOME;1=CAMINHO",
                        help="arquivo extra na raiz, ex.: "
                             "--extra AUDSRV.IRX;1=build/audsrv.irx")
    parser.add_argument("--media", choices=["cd", "dvd"], default="cd",
                        help="cd (padrao): imagem pequena, pasta CD do "
                             "OPL. dvd: padding ate >700 MiB, pasta DVD")
    parser.add_argument("--strict-opl", action="store_true",
                        help="recusa nome de saida fora do padrao OPL "
                             "MGES_001.00.<TITULO>.iso (max 32 chars)")
    args = parser.parse_args(argv)

    problems = opl_name_problems(Path(args.saida).name)
    if problems and args.strict_opl:
        print("erro: nome invalido p/ OPL: %s; use ex. "
              "MGES_001.00.MGEPS2_0056.iso" % "; ".join(problems),
              file=sys.stderr)
        return 2

    elf_path = Path(args.elf)
    out_path = Path(args.saida)
    if elf_path.resolve() == out_path.resolve():
        print("erro: saida nao pode ser o mesmo arquivo do ELF de entrada",
              file=sys.stderr)
        return 2
    try:
        elf_bytes = elf_path.read_bytes()
    except OSError as exc:
        print("erro: nao consegui ler o ELF %s: %s" % (elf_path, exc),
              file=sys.stderr)
        return 2
    extras = []
    for spec in args.extra:
        if "=" not in spec:
            print("erro: --extra espera NOME;1=CAMINHO: %s" % spec,
                  file=sys.stderr)
            return 2
        name, path = spec.split("=", 1)
        try:
            extras.append((name, Path(path).read_bytes()))
        except OSError as exc:
            print("erro: nao consegui ler extra %s: %s" % (path, exc),
                  file=sys.stderr)
            return 2
    try:
        iso = build_iso(
            elf_bytes, args.vmode, extras,
            min_total_sectors=(OPL_DVD_MIN_SECTORS
                               if args.media == "dvd" else 0))
    except ValueError as exc:
        print("erro: %s" % exc, file=sys.stderr)
        return 2
    try:
        out_path.write_bytes(iso)
    except OSError as exc:
        print("erro: nao consegui gravar %s: %s" % (out_path, exc),
              file=sys.stderr)
        return 2

    print("ISO gerada: %s" % out_path)
    print("  executavel: %s (%d bytes) -> %s no disco"
          % (elf_path, len(elf_bytes), EXEC_NAME))
    print("  SYSTEM.CNF: BOOT2 = cdrom0:\\MGES_001.00;1, VMODE = %s"
          % args.vmode)
    print("  tamanho: %d bytes (%d setores de %d)"
          % (len(iso), len(iso) // SECTOR, SECTOR))
    print("  OPL: colocar na pasta %s (midia %s); nome padrao "
          "MGES_001.00.<TITULO>.iso, max %d caracteres"
          % (opl_folder(len(iso)), args.media.upper(), OPL_NAME_MAX))
    if problems:
        print("  AVISO OPL: %s -- renomeie p/ listar no OPL, ex. "
              "MGES_001.00.MGEPS2_0056.iso" % "; ".join(problems))
    print("  nota: boot ainda nao provado no alvo; use Fast Boot "
          "(docs/ISO_BOOT.md)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
