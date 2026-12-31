# REBIRTH Architecture — MGEPS2

Decisão CEO 2026-12-31 (Maicon delegou): adoção parcial da
proposta REBIRTH do GPT. Núcleo experimental paralelo atrás de
toggle, legacy de referência intacto e compilando, migração um
subsistema por vez com A/B — pior não integra. Só branch main.

## Princípios
- Legacy = referência visual (CPU) e fallback completo.
- REBIRTH entra por configuração (compile-time/runtime), nunca
  destrói o caminho estável.
- Cada subsistema: contrato escrito, testes host, laboratório
  visual determinístico, métricas antes/depois.
- Sem reescrever a engine inteira; sem descartar progresso medido.

## Subsistema 1 (em curso): contrato de iluminação VU1
- Gouraud/fog/AO/caps idênticos CPU×VU1 (constantes header
  qwords 11-15/21 = shade_rgb).
- Produto escalar e dist2 por componente (mulx/muly/mulz +
  addy/addz) — broadcast ACC proibido para dot (regressão host).
- Clipping: guarda EE roteia cruzando near/far/borda para
  clipping geométrico CPU; ADC kill VU1 é rede de segurança,
  nunca rejeição contraditória com o contrato.
- Alpha/sombra/glow no EE até equivalência provada.
Estado: build 0488, MAE 7,30 com sombras / 4,00 sem; ver
VU1_EQUIVALENCE_REPORT.md.
