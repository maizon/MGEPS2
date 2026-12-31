# VU1 Rendering Architecture — MGEPS2

Cadeia atual (build 0476 + `9315036`), Low Poly Forest.

## Emissão (EE)

- Materiais em coletores separados: ground/road/build/env
  texturizados, flat (floresta+veículo+boneco), shadow (núcleo
  DATE), alpha (penumbra), glow. Emissão perto→longe.
- Cada coletor tem slots CPU (registradores GS prontos) e coletor
  VU1 de vértices crus (pos/uv/normal/v/cor/code), exceto
  shadow/alpha/glow, que desde `9315036` são só CPU.
- `batch_triangle` decide por triângulo:
  - skip-guard (esfera inteira no frustum) → VU1 cru;
  - guarda EE via VU0 (`vu0_clip3`): dentro de cw 0,35–115,
    |cx|,|cy| ≤1,15·cw e cz em ±cw → VU1 cru;
  - cruzando guarda/near/far/borda → clipping geométrico CPU
    (6 planos, atributos interpolados) nos slots do material;
  - coletor VU1 cheio → CPU, nunca descarte silencioso
    (`batch_drop_tris` conta o que ainda cair).
- Boneco: strip decimado com restart ADC e matriz modelo no VU1
  quando a esfera está inteira no frustum; senão lista CPU.
- Floresta emite antes do jogador com strip reservado
  (`vu_limit` reduzido), para o jogador não bloquear a lista VU1.

## VU1 (microprograma `vu1_transform.vsm`)

- Entrada: constantes 22 qwords (VP, viewport, câmera/fog, luz,
  caps, GIFtag, modelo, flags) + até 163 vértices × 3 qwords.
  Saída em DMEM 512: GIFtag + STQ/RGBAQ/XYZ2 por vértice, XGKICK.
- Loops: mundo estático (flags.w=0), modelo (1), alpha (2, hoje sem
  chamador no perfil estável). Transform, Gouraud, fog 15–70 m,
  STQ perspectivo, ADC kill de guarda (clip escalado
  x·0,6/y·0,45/z·0,9 + `fcand` com margem de latência).
- Lotes por material com FLUSHA antes de UNPACK/MSCAL (race
  UNPACK×VU1 e XGKICK×GIF no hardware real), double-buffer EE de
  staging, SyncDCache só dos ranges usados (sem FlushCache total).

## Desenho (GIF/GS)

- Por material: estado explícito (FRAME/XYOFFSET dedup, textura/
  LOD, ZBUF/ZMSK, ALPHA, TEST) via cadeia DMA REF dos slots CPU;
  se há VU1, FINISH + espera, lotes XGKICK, FINISH + espera antes
  do próximo material (PATH3 não alcança cauda PATH1).
- Opaco: alpha-test GREATER 0 + Z GEQUAL. Núcleo de sombra:
  DATE|DATM (anti-empilhamento). Alpha/glow: só Z, blend ligado,
  ABE no PRIM. Grade de cor fullscreen depois dos materiais,
  antes do HUD; estado restaurado para overlay/próximo frame.
- Ordem conhecida divergente da CPU: slots CPU do material antes
  dos lotes VU1 (ver relatório de equivalência).

## Perfil estável vigente

- Opaco: VU1. Alpha/sombra/glow: EE. Sombras de contato OFF por
  padrão (menu religa). Alvo 60 Hz, governador em 16,67 ms.
- CPU continua referência visual e fallback completo
  (Select+Quadrado ou menu FPS → VU1 HARDWARE).
