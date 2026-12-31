#!/usr/bin/env python3
"""Testa o empacotamento dos 64 chunks da cidade em CITY.BIN."""

import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TOOL = ROOT / "tools" / "pack_city.py"
SLOT = 4096
GRID = range(-4, 4)


def run(src, out):
    return subprocess.run(
        [sys.executable, str(TOOL), str(src), str(out)],
        capture_output=True, text=True)


def main():
    checks = 0

    def check(condition, message):
        nonlocal checks
        checks += 1
        if not condition:
            raise AssertionError(message)

    with tempfile.TemporaryDirectory(prefix="mgeps2_pack_city_") as tmp:
        root = Path(tmp)
        src = root / "chunks"
        src.mkdir()
        out = root / "city.bin"

        expected = {}
        for cz in GRID:
            for cx in GRID:
                index = (cz + 4) * 8 + (cx + 4)
                payload = bytes([index + 1]) * (64 + index)
                name = "chunk_%+04d_%+04d.mgck" % (cx, cz)
                (src / name).write_bytes(payload)
                expected[index] = payload

        result = run(src, out)
        check(result.returncode == 0,
              "pack_city falhou: %s%s" % (result.stdout, result.stderr))
        blob = out.read_bytes()
        check(len(blob) == 64 * SLOT,
              "CITY.BIN deveria ter exatamente 64 slots de 4096 bytes")
        for index, payload in expected.items():
            slot = blob[index * SLOT:(index + 1) * SLOT]
            check(slot[:len(payload)] == payload,
                  "payload incorreto no indice %d" % index)
            check(slot[len(payload):] == bytes(SLOT - len(payload)),
                  "padding incorreto no indice %d" % index)

        # Arquivo fora da grade e ignorado, sem deslocar os indices.
        (src / "chunk_+004_+004.mgck").write_bytes(b"fora")
        result = run(src, out)
        check(result.returncode == 0, "chunk fora da grade deveria ser ignorado")

        # Falta de um chunk deve falhar, nao criar uma imagem incompleta.
        (src / "chunk_+003_+003.mgck").unlink()
        missing_out = root / "missing.bin"
        result = run(src, missing_out)
        check(result.returncode != 0,
              "pack_city aceitou uma grade incompleta")
        check(not missing_out.exists(),
              "pack_city deixou CITY.BIN parcial apos erro")

        # Chunk maior que o slot nao pode sobrescrever o slot vizinho.
        (src / "chunk_+003_+003.mgck").write_bytes(bytes(SLOT + 1))
        large_out = root / "large.bin"
        result = run(src, large_out)
        check(result.returncode != 0,
              "pack_city aceitou chunk maior que 4096 bytes")
        check(not large_out.exists(),
              "pack_city deixou CITY.BIN parcial apos chunk grande")

    print("OK: %d verificacoes passaram (test_pack_city)" % checks)
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except AssertionError as error:
        print("FALHOU: %s" % error, file=sys.stderr)
        sys.exit(1)
