#!/usr/bin/env python3
"""Empacota chunks do editor num CITY.BIN p/ streaming do disco.

Grade 8x8, origem (-4,-4): indice = (cz+4)*8 + (cx+4), cada chunk
padded p/ 4096 bytes. Um arquivo so na raiz da ISO (raiz multi-setor
quebrou o boot no PCSX2 local, prova 2026-12-30). O runtime le
fatias de cdrom0:\\CITY.BIN;1 no offset indice*4096.
"""
import re
import sys
from pathlib import Path

SLOT = 4096


def main(argv):
    src = Path(argv[1]) if len(argv) > 1 else Path("build/cidade")
    out = Path(argv[2]) if len(argv) > 2 else Path("build/city.bin")
    blob = bytearray(SLOT * 64)
    count = 0
    for path in sorted(src.glob("chunk_*.mgck")):
        m = re.search(r"chunk_([+-]\d+)_([+-]\d+)\.mgck$", path.name)
        if not m:
            continue
        cx, cz = int(m.group(1)), int(m.group(2))
        idx = (cz + 4) * 8 + (cx + 4)
        if not 0 <= idx < 64:
            continue
        data = path.read_bytes()
        if len(data) > SLOT:
            raise SystemExit(f"chunk {path} maior que {SLOT} bytes")
        blob[idx * SLOT:idx * SLOT + len(data)] = data
        count += 1
    if count != 64:
        raise SystemExit(f"esperava 64 chunks, achei {count}")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(bytes(blob))
    print(f"CITY.BIN: 64 chunks x {SLOT} = {len(blob)} bytes -> {out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
