#!/usr/bin/env python3
"""Regressoes estaticas do contrato entre o renderer EE e o microprograma VU1."""
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]
MAIN = (ROOT / "src/platform/ps2/main.c").read_text(encoding="utf-8")
VU1 = (ROOT / "src/platform/ps2/rebirth_vu1.vsm").read_text(encoding="utf-8")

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
assert VU1.count("mulw.w\tVF23, VF16, VF00w") == 2
assert "addw.w\tVF23, VF00, VF15w" not in VU1

# VU1 must clamp tinted light coefficients to the same RGB limits
# used by shade_rgb() on the CPU path.
assert "q[21].f[0] = 1.22f;" in MAIN
assert "q[21].f[1] = 1.15f;" in MAIN
assert "q[21].f[2] = 1.12f;" in MAIN
assert VU1.count("mini.xyz\tVF23, VF23, VF17") == 2
assert VU1.count("lq\tVF17, 21(VI00)") == 2
shader_lines = VU1.splitlines()
for marker in ("mini.xyz\tVF23, VF23, VF17",):
    clamp_lines = [i for i, line in enumerate(shader_lines) if marker in line]
    load_lines = [i for i, line in enumerate(shader_lines)
                  if "lq\tVF17, 21(VI00)" in line]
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

# Captura de equivalencia: cena congelada, VU alterna por frames,
# marcador de fase. So existe em build EQUIV=1 (Makefile.ps2).
assert "#if MGE_EQUIV_CAPTURE" in MAIN
assert "vu_enabled = ((teste_frame / 120) % 2) != 0;" in MAIN
assert "elapsed = 2.0f;" in MAIN
assert "MGE_EQUIV_CAPTURE=$(EQUIV)" in (
    ROOT / "Makefile.ps2").read_text(encoding="utf-8")

# Regressoes 0484: caps nao sobrescrevem fill (VF15), loop modelo
# nao cai no alpha, PATH3 mascarado durante XGKICK, far-band e
# skip-guard seguros, prim_sprite_a inicializado por completo.
assert VU1.count("lq\tVF17, 21(VI00)") == 2
assert "lq\tVF15, 21(VI00)" not in VU1
assert VU1.count("mini.xyz\tVF23, VF23, VF17") == 2
assert "ibgtz\tVI03, mge_vu1_vert_model\n\tNOP\tNOP\n\tNOP\tb\tmge_vu1_done" in VU1
assert "packet2_vif_mskpath3(pkt, 1, 0);" in MAIN
assert "packet2_vif_mskpath3(pkt, 0, 0);" in MAIN
assert "packet2_vif_flush(pkt, 0);" in MAIN
assert "pcz[0] > pcw[0] && pcz[1] > pcw[1]" in MAIN
assert "batch_skip_guard = 0; /* esfera cortada" in MAIN
assert "have_clip = 1;" in MAIN
assert MAIN.index("prim_sprite.colorfix = PRIM_UNFIXED;") < \
    MAIN.index("prim_sprite_a = prim_sprite;")

# Alinhamento TTE (0484b): tag avanca 8 B e cada VIF code 4 B,
# entao cada CNT fecha com exatamente 2 codes. NOP a mais apos
# MSKPATH3 desalinhava o close_tag e o assert abortava para o
# browser na fase VU1 (captura equiv0484 t22+).
assert "packet2_vif_mskpath3(pkt, 0, 0);\n    packet2_chain_close_tag(pkt);" in MAIN
assert "packet2_vif_mskpath3(pkt, 1, 0);\n            packet2_vif_nop" not in MAIN
assert "if (sent != 0)\n            packet2_vif_nop(pkt, 0);" in MAIN

# Dot/fog 0488: mulax/madday/maddz com broadcast NAO e produto
# escalar: ACC.x acumulava nx*(sx+sy+sz) (terreno nx~0 => difuso
# ~0, VU1 escura MAE 24,3) e dist2 virava dx*(dx+dy+dz). Forma
# correta: mulx/muly/mulz por componente + addy/addz, nos 2 loops.
assert "mulax.x\tACC, VF18, VF09x" not in VU1
assert "mulax.x\tACC, VF27, VF27x" not in VU1
assert VU1.count("mulx.x\tVF24, VF18, VF09x") == 2
assert VU1.count("addy.x\tVF24, VF24, VF29y") == 2
assert VU1.count("addz.x\tVF24, VF24, VF28z") == 2
assert VU1.count("mulx.x\tVF29, VF27, VF27x") == 2
assert VU1.count("addz.x\tVF27, VF29, VF29z") == 2

print("VU1 stable profile: opaque VU1 + alpha CPU + shadows OFF + 60 Hz target")

# REBIRTH: microprograma novo com guarda clip exata e alpha 128;
# compat sombras/efeitos off, env CPU, lab mundo aberto/carro.
RB = (ROOT / "src/platform/ps2/rebirth_vu1.vsm").read_text(encoding="utf-8")
assert RB.count("mulw.w\tVF17, VF21, VF00w") == 2
assert "mulw.w\tVF20, VF21, VF00w" in RB
assert RB.count("mulw.w\tVF23, VF16, VF00w") == 2
assert "addw.w\tVF23, VF00, VF16w" not in RB
assert "static int cfg_effects = 0;" in MAIN
assert "b_env.vu_verts = NULL; /* compat" in MAIN
assert "MGE_EQUIV_CAPTURE != 1" in MAIN  # lab mundo aberto (menu TESTE)
assert "MGE_EQUIV_CAPTURE == 3" in MAIN
print("test_vu1_shader_contract: OK (rebirth)")
