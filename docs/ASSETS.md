# Assets — origem e licença

Regra da casa: só asset com licença livre/comercial clara
(CC0, CC-BY com atribuição registrada), gerado por nós ou
procedural. **Nunca** asset extraído de jogo comercial nem
textura/modelo sem licença conhecida — a engine deve permitir
vender jogo autoral um dia.

| Asset | Origem | Licença | Uso |
| --- | --- | --- | --- |
| Textura de fachada 128x128 (janela c/ moldura/travessa/persiana/reflexo, peitoril, sujeira, AC) | Procedural, gerada em `src/platform/ps2/main.c` (`upload_texture`) | Própria do projeto | Prédios, 4bpp via `.mgtx` + CLUT, mipmap 64/32/16 |
| Textura de asfalto 128x128 (grão, agregado, óleo, remendo, trinca, junta) | Procedural, idem | Própria | Ruas, RGBA32, mipmap 64/32/16 |
| Textura calçada/grama 128x128 (placas c/ bevel, junta, sujeira, mato) | Procedural, idem | Própria | Chão/calçada, RGBA32, mipmap 64/32/16 |
| Envmap 128x128 (céu→horizonte pêssego, sol, silhuetas) | Procedural, idem | Própria | Carro/vidro, UV pela normal do vértice |
| `assets/chunk0.obj` (monumento em arco, 8 caixas) | Gerado por script do projeto | Própria | Convertido p/ `.mgck` por `tools/chunk_tool.py`, lido de `cdrom0:\CHUNK0.MGC;1` |
| Geometria da cena de teste (prédios, carro, árvores, postes, cones, pedestres) | Procedural/determinística em código | Própria | Vitrine da engine, não é jogo final |
| Fonte 5x7 do overlay/HUD | Desenhada no projeto (`main.c`) | Própria | Debug/HUD |
| Sons (beeps, motor, batida) | Síntese procedural em código (mixer do núcleo + audsrv) | Própria | SFX da cena de teste |

Nenhum asset baixado foi usado nesta rodada: a textura
procedural de qualidade (ruído/juntas/janelas variadas/sujeira)
foi preferida a pack genérico às pressas. Se um asset CC0/CC-BY
entrar, registrar aqui URL, autor, licença e atribuição antes
do uso. Referências de estudo (capturas/análises de jogos
comerciais) ficam fora do repo e nunca viram asset.

## Pipeline de modelos (rodada GPT-tudo, 2026-12-31)

- Boneco jogável: KayKit Adventurers (Rogue), Kay Lousberg,
  **CC0 1.0** (`assets/free-cc0/`, licença em
  `KAYKIT-LICENSE.txt`). Convertido offline por
  `tools/glb_bake.py`: clips Idle/Walking/Running/Jump/Punch
  assados a 10 fps (posição int16 mm + cor RGB com shade),
  **decimação por edge-collapse protegido** na bind pose
  (weld por posição; componentes <200 tri congelados —
  olhos/fivela/brincos; custo comprimento+cor) de
  4.263 → 1.899 tri / 3.511 → 1.025 vértices, e **stripify**
  bidirecional em segmentos ≤165 vértices com restart ADC
  (2.976 vértices strip vs 12.789 em lista). Saída:
  `src/platform/ps2/rogue_baked.h` (gerado, não editar).
  Clustering foi testado e rejeitado (deformava rosto).
- Malhas/materiais da engine: `include/mgeps2/mesh.h` +
  `src/mesh.c` — normal int8 por vértice, submeshes com
  material e bounds (AABB+esfera), material reutilizável
  (albedo/alpha/textura/specular/emissive/flags env/fog/
  transparente), normais suaves, validação e bounds.
- VU1: microprograma honra ADC (code<0 = restart de strip,
  AO=|code|); GIFtag troca PRIM lista↔tristrip por lote.
- Ainda NÃO feito (honesto): strips da geometria do mundo
  (cidade procedural continua lista), dual-issue/interleave
  do VU1, double-buffer DMEM, lightmaps, skinning no VU1.
