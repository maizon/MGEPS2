#!/usr/bin/env python3
"""Teste host do tools/make_iso.py (so stdlib).

Gera uma ISO a partir de um ELF falso conhecido, rele a imagem e
parseia PVD / path tables / diretorio raiz por conta propria (sem
importar o make_iso), conferindo estrutura, conteudo byte a byte,
determinismo e rejeicao de arquivo nao-ELF.

Uso: python3 tests/test_make_iso.py
Saida: contagem de verificacoes; codigo de saida != 0 se algo falhar.
"""

import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "make_iso.py"
SECTOR = 2048

_checks = 0


def check(condition, message):
    global _checks
    _checks += 1
    if not condition:
        raise AssertionError("verificacao %d falhou: %s" % (_checks, message))


def run_tool(*args):
    return subprocess.run(
        [sys.executable, str(TOOL)] + [str(a) for a in args],
        capture_output=True, text=True)


def both16(data, offset):
    """Le campo both-endian de 16 bits e confere os dois lados."""
    little = struct.unpack_from("<H", data, offset)[0]
    big = struct.unpack_from(">H", data, offset + 2)[0]
    check(little == big, "both16 inconsistente no offset %d" % offset)
    return little


def both32(data, offset):
    """Le campo both-endian de 32 bits e confere os dois lados."""
    little = struct.unpack_from("<I", data, offset)[0]
    big = struct.unpack_from(">I", data, offset + 4)[0]
    check(little == big, "both32 inconsistente no offset %d" % offset)
    return little


def parse_directory_record(data, offset):
    """Parseia um registro de diretorio ISO9660 a partir de offset."""
    length = data[offset]
    check(length >= 34, "registro de diretorio curto demais (%d)" % length)
    record = {
        "length": length,
        "ext_attr_len": data[offset + 1],
        "extent": both32(data, offset + 2),
        "data_length": both32(data, offset + 10),
        "date7": data[offset + 18:offset + 25],
        "flags": data[offset + 25],
        "unit_size": data[offset + 26],
        "gap_size": data[offset + 27],
        "volume_seq": both16(data, offset + 28),
    }
    name_len = data[offset + 32]
    record["name"] = data[offset + 33:offset + 33 + name_len]
    expected = 33 + name_len + (0 if name_len % 2 else 1)
    check(length == expected,
          "comprimento do registro %r: %d != %d" % (record["name"], length,
                                                    expected))
    return record


def sector_of(iso, index):
    return iso[index * SECTOR:(index + 1) * SECTOR]


def main():
    # ELF falso conhecido: magic + padrao deterministico, 5000 bytes
    # (nao multiplo de 2048, p/ exercitar o padding do ultimo setor).
    fake_elf = b"\x7fELF" + bytes((i * 37 + 11) % 256 for i in range(4996))
    check(len(fake_elf) == 5000, "ELF falso deveria ter 5000 bytes")

    with tempfile.TemporaryDirectory(prefix="mgeps2_iso_") as tmp:
        tmp = Path(tmp)
        elf_path = tmp / "fake.elf"
        elf_path.write_bytes(fake_elf)
        iso_path = tmp / "mgeps2.iso"

        result = run_tool(elf_path, iso_path)
        check(result.returncode == 0,
              "make_iso falhou: %s%s" % (result.stdout, result.stderr))
        iso = iso_path.read_bytes()

        # -- tamanho total / setores ------------------------------------
        exec_sectors = (len(fake_elf) + SECTOR - 1) // SECTOR   # 3
        total_sectors = 22 + exec_sectors                       # 25
        check(len(iso) % SECTOR == 0, "ISO nao e multiplo de 2048")
        check(len(iso) == total_sectors * SECTOR,
              "tamanho da ISO: %d != %d" % (len(iso), total_sectors * SECTOR))
        check(iso[:16 * SECTOR] == b"\x00" * (16 * SECTOR),
              "area de sistema (setores 0-15) deveria ser zeros")

        # -- PVD (setor 16) ---------------------------------------------
        pvd = sector_of(iso, 16)
        check(pvd[0] == 1, "tipo do PVD deveria ser 1")
        check(pvd[1:6] == b"CD001", "magic CD001 ausente no PVD")
        check(pvd[6] == 1, "versao do PVD deveria ser 1")
        check(pvd[7] == 0, "byte nao usado do PVD deveria ser 0")
        check(pvd[8:40] == b"PLAYSTATION".ljust(32, b" "),
              "system id inesperado: %r" % pvd[8:40])
        check(pvd[40:72] == b"MGEPS2".ljust(32, b" "),
              "volume id deveria ser MGEPS2 com espacos: %r" % pvd[40:72])
        check(pvd[72:80] == b"\x00" * 8, "bytes 72-79 do PVD deveriam ser 0")
        check(both32(pvd, 80) == total_sectors,
              "volume space size != total de setores")
        check(pvd[88:120] == b"\x00" * 32,
              "escape sequences do PVD deveriam ser 0")
        check(both16(pvd, 120) == 1, "volume set size deveria ser 1")
        check(both16(pvd, 124) == 1, "volume sequence number deveria ser 1")
        check(both16(pvd, 128) == SECTOR, "logical block size != 2048")
        path_table_size = both32(pvd, 132)
        check(path_table_size == 10,
              "path table size deveria ser 10, veio %d" % path_table_size)
        loc_l = struct.unpack_from("<I", pvd, 140)[0]
        check(loc_l == 18, "path table L deveria estar no setor 18")
        check(struct.unpack_from("<I", pvd, 144)[0] == 0,
              "path table L opcional deveria ser 0")
        loc_m = struct.unpack_from(">I", pvd, 148)[0]
        check(loc_m == 19, "path table M deveria estar no setor 19")
        check(struct.unpack_from(">I", pvd, 152)[0] == 0,
              "path table M opcional deveria ser 0")

        root_in_pvd = parse_directory_record(pvd, 156)
        check(root_in_pvd["length"] == 34, "registro da raiz no PVD != 34")
        check(root_in_pvd["name"] == b"\x00", "raiz no PVD deveria ser 0x00")
        check(root_in_pvd["extent"] == 20, "raiz deveria estar no setor 20")
        check(root_in_pvd["data_length"] == SECTOR,
              "tamanho do diretorio raiz != 2048")
        check(root_in_pvd["flags"] == 2, "raiz deveria ter flag de diretorio")
        check(root_in_pvd["volume_seq"] == 1, "volume seq da raiz != 1")

        check(pvd[190:318] == b" " * 128, "volume set id deveria ser espacos")
        check(pvd[318:446] == b"MAIZON".ljust(128, b" "),
              "publisher id inesperado")
        check(pvd[446:574] == b"MGEPS2 MAKE_ISO".ljust(128, b" "),
              "preparer id inesperado")
        check(pvd[574:702] == b"MGEPS2".ljust(128, b" "),
              "application id inesperado")
        check(pvd[702:739] == b" " * 37, "copyright id deveria ser espacos")
        check(pvd[739:776] == b" " * 37, "abstract id deveria ser espacos")
        check(pvd[776:813] == b" " * 37,
              "bibliographic id deveria ser espacos")
        fixed17 = b"2026123000000000\x00"
        check(pvd[813:830] == fixed17, "data de criacao inesperada")
        check(pvd[830:847] == fixed17, "data de modificacao inesperada")
        check(pvd[847:864] == b"0000000000000000\x00",
              "expiracao deveria ser nao especificada")
        check(pvd[864:881] == fixed17, "data efetiva inesperada")
        check(pvd[881] == 1, "file structure version deveria ser 1")
        check(pvd[882] == 0, "byte reservado 882 deveria ser 0")
        check(pvd[883:] == b"\x00" * (SECTOR - 883),
              "application use/reservado do PVD deveria ser zeros")

        # -- terminador (setor 17) --------------------------------------
        term = sector_of(iso, 17)
        check(term[0] == 255, "tipo do terminador deveria ser 255")
        check(term[1:6] == b"CD001", "magic CD001 ausente no terminador")
        check(term[6] == 1, "versao do terminador deveria ser 1")
        check(term[7:] == b"\x00" * (SECTOR - 7),
              "resto do terminador deveria ser zeros")

        # -- path tables L e M ------------------------------------------
        table_l = sector_of(iso, loc_l)[:path_table_size]
        table_m = sector_of(iso, loc_m)[:path_table_size]
        check(table_l[0] == 1 and table_l[1] == 0,
              "cabecalho da path table L inesperado")
        check(struct.unpack_from("<I", table_l, 2)[0] == 20,
              "extent da raiz na path table L != 20")
        check(struct.unpack_from("<H", table_l, 6)[0] == 1,
              "pai da raiz na path table L != 1")
        check(table_l[8] == 0 and table_l[9] == 0,
              "identificador/padding da raiz na path table L inesperado")
        check(table_m[0] == 1 and table_m[1] == 0,
              "cabecalho da path table M inesperado")
        check(struct.unpack_from(">I", table_m, 2)[0] == 20,
              "extent da raiz na path table M != 20")
        check(struct.unpack_from(">H", table_m, 6)[0] == 1,
              "pai da raiz na path table M != 1")
        check(table_m[8] == 0 and table_m[9] == 0,
              "identificador/padding da raiz na path table M inesperado")
        # Consistencia L x M: mesmos valores, endians trocados.
        check(struct.unpack_from("<I", table_l, 2)[0]
              == struct.unpack_from(">I", table_m, 2)[0],
              "path tables L/M discordam no extent")
        check(sector_of(iso, loc_l)[path_table_size:]
              == b"\x00" * (SECTOR - path_table_size),
              "resto do setor da path table L deveria ser zeros")
        check(sector_of(iso, loc_m)[path_table_size:]
              == b"\x00" * (SECTOR - path_table_size),
              "resto do setor da path table M deveria ser zeros")

        # -- diretorio raiz (setor 20) ----------------------------------
        root = sector_of(iso, 20)
        records = []
        offset = 0
        while offset < SECTOR and root[offset] != 0:
            record = parse_directory_record(root, offset)
            records.append(record)
            offset += record["length"]
        check(root[offset:] == b"\x00" * (SECTOR - offset),
              "resto do diretorio raiz deveria ser zeros")
        check(len(records) == 4,
              "raiz deveria ter 4 registros, tem %d" % len(records))
        by_name = {r["name"]: r for r in records}
        check(set(by_name) == {b"\x00", b"\x01", b"MGES_001.00;1",
                               b"SYSTEM.CNF;1"},
              "nomes na raiz inesperados: %r" % sorted(by_name))
        for name in (b"\x00", b"\x01"):
            rec = by_name[name]
            check(rec["extent"] == 20, "%r deveria apontar p/ a raiz" % name)
            check(rec["data_length"] == SECTOR, "%r tamanho != 2048" % name)
            check(rec["flags"] == 2, "%r deveria ser diretorio" % name)
        for rec in records:
            check(rec["ext_attr_len"] == 0, "ext attr len deveria ser 0")
            check(rec["unit_size"] == 0 and rec["gap_size"] == 0,
                  "interleave deveria ser 0")
            check(rec["volume_seq"] == 1, "volume seq deveria ser 1")
            check(rec["date7"] == bytes([126, 12, 30, 0, 0, 0, 0]),
                  "data de 7 bytes inesperada: %r" % rec["date7"])

        # -- SYSTEM.CNF byte a byte -------------------------------------
        cnf_rec = by_name[b"SYSTEM.CNF;1"]
        check(cnf_rec["flags"] == 0, "SYSTEM.CNF nao deveria ser diretorio")
        check(cnf_rec["extent"] == 21, "SYSTEM.CNF deveria estar no setor 21")
        expected_cnf = (b"BOOT2 = cdrom0:\\MGES_001.00;1\r\n"
                        b"VER = 1.00\r\n"
                        b"VMODE = NTSC\r\n")
        check(cnf_rec["data_length"] == len(expected_cnf),
              "tamanho do SYSTEM.CNF no diretorio != %d" % len(expected_cnf))
        cnf_data = iso[cnf_rec["extent"] * SECTOR:
                       cnf_rec["extent"] * SECTOR + cnf_rec["data_length"]]
        check(cnf_data == expected_cnf,
              "SYSTEM.CNF difere byte a byte: %r" % cnf_data)
        cnf_sector = sector_of(iso, cnf_rec["extent"])
        check(cnf_sector[len(expected_cnf):]
              == b"\x00" * (SECTOR - len(expected_cnf)),
              "padding do setor do SYSTEM.CNF deveria ser zeros")

        # -- executavel byte a byte -------------------------------------
        exec_rec = by_name[b"MGES_001.00;1"]
        check(exec_rec["flags"] == 0, "executavel nao deveria ser diretorio")
        check(exec_rec["extent"] == 22,
              "executavel deveria comecar no setor 22")
        check(exec_rec["data_length"] == len(fake_elf),
              "tamanho do executavel no diretorio != tamanho do ELF")
        exec_data = iso[exec_rec["extent"] * SECTOR:
                        exec_rec["extent"] * SECTOR + exec_rec["data_length"]]
        check(exec_data == fake_elf,
              "executavel na ISO difere byte a byte do ELF de entrada")
        tail = iso[exec_rec["extent"] * SECTOR + len(fake_elf):]
        check(tail == b"\x00" * (exec_sectors * SECTOR - len(fake_elf)),
              "padding apos o executavel deveria ser zeros")
        # Extents nao se sobrepoem e cabem no volume.
        check(cnf_rec["extent"] + 1 <= exec_rec["extent"],
              "extents de SYSTEM.CNF e executavel se sobrepoem")
        check(exec_rec["extent"] + exec_sectors == total_sectors,
              "executavel deveria terminar no fim do volume")

        # -- arquivo extra exigido pelo streaming da cidade -------------
        city_payload = bytes((i * 19 + 7) % 256 for i in range(64 * 4096))
        city_path = tmp / "city.bin"
        city_path.write_bytes(city_payload)
        city_iso_path = tmp / "mgeps2_city.iso"
        result = run_tool(
            elf_path, city_iso_path,
            "--extra", "CITY.BIN;1=" + str(city_path))
        check(result.returncode == 0,
              "make_iso com CITY.BIN falhou: %s" % result.stderr)
        city_iso = city_iso_path.read_bytes()
        city_root = sector_of(city_iso, 20)
        city_records = []
        city_offset = 0
        while city_offset < SECTOR and city_root[city_offset] != 0:
            rec = parse_directory_record(city_root, city_offset)
            city_records.append(rec)
            city_offset += rec["length"]
        city_by_name = {rec["name"]: rec for rec in city_records}
        check(b"CITY.BIN;1" in city_by_name,
              "CITY.BIN nao aparece no diretorio raiz da ISO")
        city_rec = city_by_name[b"CITY.BIN;1"]
        check(city_rec["data_length"] == len(city_payload),
              "tamanho de CITY.BIN no diretorio difere do payload")
        city_start = city_rec["extent"] * SECTOR
        check(city_iso[city_start:city_start + len(city_payload)] ==
              city_payload, "conteudo de CITY.BIN difere byte a byte")
        check(city_rec["extent"] + 128 <= len(city_iso) // SECTOR,
              "extents de CITY.BIN ultrapassam o volume")

        # -- determinismo -----------------------------------------------
        iso2_path = tmp / "mgeps2_b.iso"
        result = run_tool(elf_path, iso2_path)
        check(result.returncode == 0, "segunda geracao falhou")
        check(iso2_path.read_bytes() == iso,
              "duas geracoes do mesmo ELF geraram bytes diferentes")

        # -- VMODE PAL ----------------------------------------------------
        pal_path = tmp / "mgeps2_pal.iso"
        result = run_tool(elf_path, pal_path, "--vmode", "PAL")
        check(result.returncode == 0, "geracao PAL falhou: %s" % result.stderr)
        pal_iso = pal_path.read_bytes()
        expected_pal = (b"BOOT2 = cdrom0:\\MGES_001.00;1\r\n"
                        b"VER = 1.00\r\n"
                        b"VMODE = PAL\r\n")
        check(pal_iso[21 * SECTOR:21 * SECTOR + len(expected_pal)]
              == expected_pal,
              "SYSTEM.CNF PAL difere byte a byte")
        check(len(pal_iso) == len(iso), "ISO PAL mudou de tamanho")

        # -- rejeicao de nao-ELF ------------------------------------------
        bad_path = tmp / "nao_elf.bin"
        bad_path.write_bytes(b"isto nao e um executavel ELF, e texto puro")
        bad_iso = tmp / "nao_deveria_existir.iso"
        result = run_tool(bad_path, bad_iso)
        check(result.returncode != 0, "arquivo nao-ELF foi aceito")
        check("ELF" in result.stderr,
              "erro de nao-ELF deveria mencionar ELF: %r" % result.stderr)
        check(not bad_iso.exists(), "ISO foi gerada a partir de nao-ELF")

        short_path = tmp / "curto.bin"
        short_path.write_bytes(b"\x7fEL")   # magic truncado
        result = run_tool(short_path, tmp / "curto.iso")
        check(result.returncode != 0, "arquivo com magic truncado foi aceito")
        check(not (tmp / "curto.iso").exists(),
              "ISO foi gerada a partir de magic truncado")

        result = run_tool(tmp / "inexistente.elf", tmp / "x.iso")
        check(result.returncode != 0, "ELF inexistente foi aceito")

    print("OK: %d verificacoes passaram (test_make_iso)" % _checks)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except AssertionError as exc:
        print("FALHOU apos %d verificacoes: %s" % (_checks, exc),
              file=sys.stderr)
        sys.exit(1)
