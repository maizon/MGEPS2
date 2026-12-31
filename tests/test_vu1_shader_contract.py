#!/usr/bin/env python3
"""Regressoes estaticas do contrato entre o renderer EE e o microprograma VU1."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
MAIN = (ROOT / "src/platform/ps2/main.c").read_text(encoding="utf-8")
VU1 = (ROOT / "src/platform/ps2/vu1_transform.vsm").read_text(encoding="utf-8")

# O renderer CPU e o VU1 precisam usar o mesmo intervalo atmosferico:
# fog inicia em 15 m (15^2) e termina em 70 m (70^2 - 15^2):
# escala do mapa Low Poly Forest (94 m), fundo dissolve no horizonte.
assert re.search(r"dist_sq\s*-\s*225\.0f\)\s*/\s*4675\.0f", MAIN)
assert "q[6].f[3] = 225.0f;" in MAIN
assert "q[7].f[3] = 1.0f / 4675.0f;" in MAIN
assert VU1.count("loi\t225") == 2
assert "loi\t2025" not in VU1

# Opaque VU1 vertices must write alpha=128 (MSB set), as CPU does.
# VF15.w is the fill-light coefficient (1.0); alpha lives in VF16.w.
assert VU1.count("addw.w\tVF23, VF00, VF16w") == 2
assert "addw.w\tVF23, VF00, VF15w" not in VU1

# VU1 must clamp tinted light coefficients to the same RGB limits
# used by shade_rgb() on the CPU path.
assert "q[21].f[0] = 1.22f;" in MAIN
assert "q[21].f[1] = 1.15f;" in MAIN
assert "q[21].f[2] = 1.12f;" in MAIN
assert VU1.count("mini.xyz\tVF23, VF23, VF15") == 2
assert VU1.count("lq\tVF15, 21(VI00)") == 2
shader_lines = VU1.splitlines()
for marker in ("mini.xyz\tVF23, VF23, VF15",):
    clamp_lines = [i for i, line in enumerate(shader_lines) if marker in line]
    load_lines = [i for i, line in enumerate(shader_lines)
                  if "lq\tVF15, 21(VI00)" in line]
    assert len(clamp_lines) == len(load_lines) == 2
    assert all(clamp - load >= 5
               for load, clamp in zip(load_lines, clamp_lines))

# CPU fallback deve sombrear alpha=128 como AO cheio, igual ao VU1.
assert "if (alpha >= 128)" in MAIN
assert "float ao = alpha == 128 ? 1.0f :" in MAIN

# O clipping precisa preservar normais Gouraud e AO por vertice.
assert "gin[i].normal = tri[i].normal;" in MAIN
assert "v.normal = gv->normal;" in MAIN
assert "out.normal.x = lerp(a->normal.x, b->normal.x, t);" in (
    ROOT / "src/clip.c"
).read_text(encoding="utf-8")

# Saturacao do coletor VU1 e segmentos rejeitados devem cair no CPU,
# nunca desaparecer silenciosamente da cena.
assert "Coletor VU1 cheio: continua no caminho CPU abaixo." in MAIN
assert "for (j = run_start; j < i; j++)" in MAIN
assert "for (j = run_start; j + 2 < n; j++)" in MAIN
assert "batch_drop_tris += i - run_start" not in MAIN

# O caminho otimizado do terreno distante ja chega sombreado; a flag
# explicita impede que batch_vertex aplique Gouraud duas vezes.
assert "int pre_shaded)" in MAIN
assert "if (!pre_shaded)" in MAIN
assert "dep[k], invw[k], 1);" in MAIN

# Os dois caminhos opacos (estatico e modelo) usam o mesmo fog.
assert VU1.count("loi\t225") == 2

# Perfil estavel: opaco segue na VU1; alpha/sombras/glow ficam no EE,
# que aplica fog e clipping completo. Sombras iniciam desligadas.
assert "static int cfg_fps_cap = 60;" in MAIN
assert "static int cfg_shadows = 0;" in MAIN
assert "if (!cfg_shadows) return;" in MAIN
assert "b_shadow.vu_verts = NULL;" in MAIN
assert "b_alpha.vu_verts = NULL;" in MAIN
assert "b_glow.vu_verts = NULL;" in MAIN
assert "b_shadow.vu_alpha = 0;" in MAIN
assert "b_alpha.vu_alpha = 0;" in MAIN
assert "b_glow.vu_alpha = 0;" in MAIN
assert "cfg_fps_cap == 60 ? 16.67f : 33.33f" in MAIN

print("VU1 stable profile: opaque VU1 + alpha CPU + shadows OFF + 60 Hz target")
