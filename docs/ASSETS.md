# Assets — origem e licença

Regra da casa: só asset com licença livre/comercial clara
(CC0, CC-BY com atribuição registrada), gerado por nós ou
procedural. **Nunca** asset extraído de jogo comercial nem
textura/modelo sem licença conhecida — a engine deve permitir
vender jogo autoral um dia.

| Asset | Origem | Licença | Uso |
| --- | --- | --- | --- |
| Textura de fachada 64x64 (janelas, sujeira, variação) | Procedural, gerada em `src/platform/ps2/main.c` (`upload_texture`) | Própria do projeto | Prédios, 4bpp via `.mgtx` + CLUT, mipmap 32/16/8 |
| Textura de asfalto 64x64 (grão, manchas, trinca) | Procedural, idem | Própria | Ruas, RGBA32, mipmap 32/16/8 |
| Textura grama/calçada 64x64 (ruído, juntas) | Procedural, idem | Própria | Chão/calçada, RGBA32, mipmap 32/16/8 |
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
