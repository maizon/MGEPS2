# Lighting Pipeline / Lightmaps — MGEPS2

Frente: iluminação e lightmaps. Módulo reutilizável em
`include/mgeps2/lighting.h` + `src/lighting.c`, testes em
`tests/test_lighting.c`. Ligado ao build host (`CORE_SRC`,
`build/test_lighting`) e ao build EE (`build/ee_lighting.o`).

## O que já existia (auditoria)

- Gouraud por vértice CPU (`shade_rgb`) e VU1 com os mesmos
  coeficientes: ambiente + hemisfério + sol quente com wrap +
  fill frio do céu, AO escalar no canal alfa do vértice emitido.
- `mge_fx_daylight_at()` existia, mas só alimentava parte do céu;
  fog e coeficientes de luz eram constantes separadas no
  `main.c`/qwords do VU1.
- AO/sombra da demo real eram heurísticas locais (gradiente de
  fachada, sombra projetada desenhada), sem sistema reutilizável.
- Não havia lightmap, AO por oclusão, sombra assada por raio,
  luz pontual, especular de material nem color grading.

## O que entrou

1. **Fonte única de parâmetros** (`mge_lighting_params`):
   `mge_lighting_params_golden()` reproduz exatamente os
   coeficientes atuais CPU/VU1 (teste compara 8 normais contra a
   fórmula antiga), e `mge_lighting_params_from_daylight()` faz
   `mge_fx_daylight_at()` controlar céu/fog, cor/intensidade do
   sol, ambiente, hemisfério e fill de forma coerente.
2. **Avaliação dinâmica barata**: `mge_lighting_irradiance()` +
   `mge_lighting_shade()` com material (especular Blinn, envmap
   aproximado por fresnel, emissivo, UNLIT) e até 8 luzes
   pontuais com atenuação quadrática e corte por raio.
3. **Bake estático por vértice** (`mge_baked_light`, 4 B/vértice,
   128 = neutro): sombra projetada por raio contra AABBs
   oclusoras (opacidade parcial = copa/grade), AO hemisférico
   determinístico de Fibonacci (16 amostras padrão), luzes
   pontuais difusas. `mge_lighting_bake_mesh()` assa a malha
   inteira usando normais/materiais/submeshes existentes;
   UNLIT vira neutro; entrada inválida retorna -1 sem escrever.
4. **Lightmap em textura**: shelf packing de atlas com padding,
   resolução por área de mundo (texels/metro), UV2→UV de atlas,
   rasterização baricêntrica do triângulo com posição/normal/AO
   interpolados, dilatação de costura e amostragem bilinear.
   `mge_lightmap_vram_bytes()` orça RGB565/RGBA32 com/sem mips.
5. **Color grading** exposure/contraste/saturação e fog
   smoothstep na mesma fonte de parâmetros.

## Decisão de arquitetura PS2 (importante)

O GS amostra **uma textura por primitiva**. Lightmap em textura
como segundo passe multiplicativo em toda a cena custaria fill
rate e trocas de estado que o orçamento de 33,33 ms não tem.
Ordem de uso recomendada:

1. **Vértice assado** para mundo estático (prédios, terreno,
   ruas): 4 B/vértice, Gouraud interpola de graça, zero VRAM,
   zero passe extra. É o caminho principal.
2. **Lightmap em textura** só onde a densidade de vértices é
   baixa demais (terreno grande, fachada plana) e assado
   **offline dentro do atlas difuso** ou como material dedicado
   sem textura difusa concorrente.
3. **Dinâmico** (sol/hemisfério/especular/pontuais) só para
   personagem, veículos e props móveis.

## Integração pendente (não feita nesta frente)

- `main.c`/`realmap_demo.h`/`vu1_transform.vsm` não foram
  tocados: outra frente está corrigindo o triângulo VU1 no PS2
  real nesses arquivos. A ligação é trocar as constantes
  duplicadas (`FOG_*`, qwords 7/8/11–15, `shade_rgb`) pela fonte
  `mge_lighting_params_golden()` — sem mudança visual, provado
  pelo teste de equivalência — e depois alimentar o AO escalar
  atual com `mge_baked_light` por vértice estático.
- Oclusores AABB da cidade real (247 prédios) ainda precisam ser
  gerados pelo pipeline do mapa para o bake de sombra/AO valer
  na demo; hoje o bake está provado em testes host, não na cena.
- Sem prova em PCSX2/ARMSX2/PS2 real nesta frente: host prova a
  matemática, não FPS nem imagem no alvo.

## Orçamento

- Bake: offline/carregamento. AO 16 amostras × oclusores por
  vértice é caro demais para frame e não deve rodar no loop.
- Runtime assado: multiplicação por vértice no emissor/VU1,
  mesmo custo do AO escalar atual.
- Atlas 128×128 RGB565 = 32 KiB sem mips (~42 KiB com mips),
  contra ~44 páginas livres estimadas de VRAM: cabe um atlas
  modesto, não vários. Vertex bake continua preferível.
