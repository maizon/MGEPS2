# MGEPS2 — Renderizador de mundo aberto (auditoria + fases)

Meta: 30 FPS estáveis no PS2 real, gráficos refinados, ambientes
naturais. Inspiração de qualidade: GTA San Andreas PS2 / conceitos
SkyGFX reproduzidos nativamente (sem dependência Windows/D3D9/
RenderWare, sem asset/código de terceiro).

## Auditoria (estado antes desta rodada, build 0118)

- Renderer concentrado em `src/platform/ps2/main.c` (~6,8k linhas)
  + `realmap_demo.h` (demo Crato OSM/SRTM). Engine/demo separados
  na prática, mas renderer ainda não é módulo próprio.
- VU1 próprio dual-issue (~83-113 pares/vértice), strips do mundo
  (terreno/rua/fachada) e do boneco, Gouraud+fog+STQ no VU1.
- **Bug PS2 real (foto build 56/118): triângulo gigante com VU1.**
  Causas: strip do mundo entrava cru no VU1 sem guarda EE —
  triângulo cruzando near/borda dependia só do ADC kill do
  microprograma; `fcget` lia 4 vértices de histórico (matava
  triângulo válido e não garantia o cruzamento). Emulador mascara.
- Terreno: SRTM 25x25 na demo, sem módulo reutilizável de engine.
- Céu: 32 faixas + sol/nuvens sprite; `mge_fx_daylight_at()`
  existia mas não era usado pelo renderer.
- Materiais: distritos (centro/residencial/leste), AO assada por
  vértice, sombras projetadas+contato, envmap carro/vidro.
- Streaming/chunks: cache LRU/prefetch/formatos próprios existem;
  residente ainda não desenha (não confundir com streaming autoral).
- VRAM ~470/512 páginas; coletores VU1 ~3,9k tri/frame na cena.

## Rodada 0120 (esta entrega)

1. **Triângulo VU1 perfeito (guarda em 3 camadas):**
   - EE: strip do mundo classificado por triângulo com a mesma
     guarda da lista (cw>0,35, |cx|,|cy|≤1,15cw). Run dentro =
     strip VU1; cruzando = clipping CPU completo (Sutherland)
     nos slots do mesmo material. Sem spike, sem buraco.
   - Boneco: esfera fora do frustum ⇒ caminho CPU com clipping.
   - VU1: `fcand 0x3FFFF` (últimos 3 vértices, monta no dvp-as)
     no lugar de `fcget`; ADC kill continua como rede de segurança.
2. **Terrain Renderer reutilizável** (`include/mgeps2/terrain.h`,
   `src/terrain.c`, `tests/test_terrain.c`): heightmap bilinear
   (colisão=desenho), normal, slope, material por
   altitude/inclinação/umidade (grama/terra/rocha/areia/cascalho/
   úmido), LOD 1/2/4/8, geração determinística multi-oitava+
   ridged+planície. Demo usa mistura de material por inclinação
   no vertex color do terreno real.
3. **Sky/timecycle:** `mge_fx_daylight_at(16h)` controla o zênite
   do gradiente (mistura 35% com a direção de arte atual).
4. **Sombras:** projetada mais curta e leve (faixa escura chapada
   no gramado reduzida), contato mais leve. Grama mais rica.

## Fases seguintes (ordem, sem prometer FPS sem medição)

1. Terrain LOD com stitching/geomorphing nos chunks + estradas
   adaptadas à topografia (corte/aterro) na demo procedural.
2. Materiais de terreno com textura por material (paletizada,
   mip, batching) em vez de só vertex color.
3. Sky dome 3D + nuvens texturizadas em camadas (UV animado),
   timecycle dirigindo fog/sol/Gouraud por uma fonte só.
4. Lightmaps/AO assada em textura, sombras assadas estáticas.
5. Vegetação: impostors/billboards distantes, batching por célula.
6. Profiler EE/VU0/VU1/DMA/VIF/GIF/GS/VRAM separado + P95/P99
   em rota no PS2 real; otimizar pelo gargalo medido.
7. Validação: host, EE, ISO OPL, PCSX2, ARMSX2, PS2 real.

Não declarar 30 FPS cravados nem nota 9 sem prova no alvo do
Maicon (foto/vídeo + FPS/FT/MS/P95/VU + nota dele).
