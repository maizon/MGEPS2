#!/usr/bin/env python3
"""Regressoes estaticas do contrato entre o renderer EE e o microprograma VU1."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
MAIN = (ROOT / "src/platform/ps2/main.c").read_text(encoding="utf-8")
VU1 = (ROOT / "src/platform/ps2/vu1_transform.vsm").read_text(encoding="utf-8")

# O renderer CPU e o VU1 precisam usar o mesmo intervalo atmosferico:
# fog inicia em 70 m (70^2) e termina em 145 m (145^2 - 70^2).
assert re.search(r"dist_sq\s*-\s*4900\.0f\)\s*/\s*16125\.0f", MAIN)
assert "q[6].f[3] = 4900.0f;" in MAIN
assert "q[7].f[3] = 1.0f / 16125.0f;" in MAIN
assert VU1.count("loi\t4900") == 2
assert "loi\t2025" not in VU1

# CPU fallback deve sombrear alpha=128 como AO cheio, igual ao VU1.
assert "if (alpha >= 128)" in MAIN
assert "float ao = alpha == 128 ? 1.0f :" in MAIN

# Os dois caminhos opacos (estatico e modelo) usam o mesmo fog.
assert VU1.count("loi\t4900") == 2

print("VU1 shader contract: fog CPU/VU1 alinhado (70m-145m)")
