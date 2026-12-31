#!/usr/bin/env python3
"""Teste host das regras OPL do tools/make_iso.py (so stdlib).

Regra de todas as builds: nome MGES_001.00.<TITULO>.iso com no
maximo 32 caracteres; imagem < 700 MiB e midia CD (pasta CD do
OPL), > 700 MiB e DVD (pasta DVD); --media dvd preenche o volume
ate passar de 700 MiB com o PVD acompanhando.

Uso: python3 tests/test_opl_iso.py
"""

import importlib.util
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location(
    "make_iso", ROOT / "tools" / "make_iso.py")
make_iso = importlib.util.module_from_spec(spec)
spec.loader.exec_module(make_iso)

_checks = 0


def check(condition, message):
    global _checks
    _checks += 1
    if not condition:
        raise AssertionError("verificacao %d falhou: %s" % (_checks, message))


def main():
    # Nome: padrao OPL aceito, nome longo antigo recusado.
    check(make_iso.opl_name_problems("MGES_001.00.MGEPS2_0056.iso") == [],
          "nome padrao OPL deveria ser aceito")
    old = "MGEPS2-0056-gpt-tudo-strip-decimado.iso"
    check(len(old) == 39, "nome antigo de referencia tem 39 chars")
    check(len(make_iso.opl_name_problems(old)) == 2,
          "nome antigo deveria falhar em tamanho e padrao")
    check(make_iso.opl_name_problems("MGES_001.00.TITULO_LONGO_DEMAIS.iso"),
          "titulo que estoura 32 chars deveria falhar")

    # Pasta pela midia: ~4 MB = CD; acima de 700 MiB = DVD.
    check(make_iso.opl_folder(3934208) == "CD", "4 MB deveria ser CD")
    check(make_iso.opl_folder(make_iso.OPL_CD_MAX_BYTES - 1) == "CD",
          "logo abaixo de 700 MiB deveria ser CD")
    check(make_iso.opl_folder(make_iso.OPL_CD_MAX_BYTES) == "DVD",
          "700 MiB deveria ser DVD")
    check(make_iso.OPL_DVD_MIN_SECTORS * make_iso.SECTOR
          > make_iso.OPL_CD_MAX_BYTES,
          "minimo DVD deveria passar de 700 MiB")

    # Padding de volume (versao pequena do --media dvd): PVD e
    # tamanho final acompanham, SYSTEM.CNF continua no lugar.
    fake_elf = b"\x7fELF" + b"\x00" * 4092
    iso = make_iso.build_iso(fake_elf, min_total_sectors=64)
    check(len(iso) == 64 * make_iso.SECTOR, "padding nao atingiu o total")
    pvd = iso[16 * make_iso.SECTOR:17 * make_iso.SECTOR]
    check(struct.unpack_from("<I", pvd, 80)[0] == 64,
          "volume space size do PVD nao acompanhou o padding")
    check(iso[21 * make_iso.SECTOR:21 * make_iso.SECTOR + 6] == b"BOOT2 ",
          "SYSTEM.CNF saiu do setor 21 com padding")
    check(iso[40 * make_iso.SECTOR:] == b"\x00" * (24 * make_iso.SECTOR),
          "area de padding deveria ser zeros")
    plain = make_iso.build_iso(fake_elf)
    # So o volume space size do PVD muda; dados (setor 17 em diante)
    # ficam byte a byte iguais.
    check(iso[17 * make_iso.SECTOR:len(plain)]
          == plain[17 * make_iso.SECTOR:],
          "padding nao deveria alterar os setores de dados")

    # CLI: --strict-opl recusa nome ruim e aceita o padrao.
    with tempfile.TemporaryDirectory(prefix="mgeps2_opl_") as tmp:
        tmp = Path(tmp)
        elf = tmp / "fake.elf"
        elf.write_bytes(fake_elf)
        bad = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "make_iso.py"),
             str(elf), str(tmp / old), "--strict-opl"],
            capture_output=True, text=True)
        check(bad.returncode != 0, "--strict-opl aceitou nome invalido")
        check(not (tmp / old).exists(), "ISO gerada com nome invalido")
        good = subprocess.run(
            [sys.executable, str(ROOT / "tools" / "make_iso.py"),
             str(elf), str(tmp / "MGES_001.00.MGEPS2_0056.iso"),
             "--strict-opl"],
            capture_output=True, text=True)
        check(good.returncode == 0,
              "--strict-opl recusou nome padrao: %s" % good.stderr)
        check("pasta CD" in good.stdout,
              "saida deveria indicar a pasta CD do OPL")

    print("OK: %d verificacoes passaram (test_opl_iso)" % _checks)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except AssertionError as exc:
        print("FALHOU apos %d verificacoes: %s" % (_checks, exc),
              file=sys.stderr)
        sys.exit(1)
