# MGEPS2 — capacidades (estado honesto 2026-12-30, ~73%)

Meta: **totalmente capaz** como engine homebrew de mundo aberto
de PS2 **e um pouco mais**, sem copiar código nem asset de
ninguém. A cena do carrinho/cidade é **vitrine de teste da
engine**, não jogo final. Percentual e regra de prova em
`docs/PARIDADE_100.md`; assets e licenças em `docs/ASSETS.md`.

Legenda: ✅ provado · 🔨 existe, prova parcial · ⏳ planejado

## Núcleo (testado no PC, `make test` verde)
- ✅ Arena, matemática 3D, câmera/frustum, clipping genérico
- ✅ Chunks/LOD, streaming com prioridade, cache LRU + prefetch
- ✅ Colisão AABB/esfera/raio, personagem, veículo arcade
- ✅ Animação quaternion/blend/skinning, IA A*, VM de missões
- ✅ Mixer de áudio, save com checksum, HUD/radar, corrida
  (checkpoints/volta) como sistema reutilizável
- ✅ Ferramentas: chunk_tool (OBJ→.mgck, --budget/--report),
  texture_tool (.mgtx 4bpp/8bpp), make_iso.py

## Plataforma PS2 (ELF provado no PCSX2 local e ARMSX2)
- ✅ GS double buffer 640x448, DMA GIF/VIF1, fog, céu
- ✅ VU1 microprograma próprio (fallback CPU), VU0 macromode
  (COP2) em distâncias com contador no overlay
- ✅ Materiais por textura + mipmapping seletivo (fachada
  4bpp, asfalto, grama; níveis 32/16/8, bias de LOD)
- ✅ Luz golden hour: tint quente/frio por face, sombra
  assada longa, oclusão na base, bloom falso
- ✅ Partículas (drift), props densos perto da câmera,
  faixas de pedestre, placas, postes com piscina de luz
- ✅ Áudio SPU2 via audsrv do disco: beeps, motor por RPM,
  batida (audibilidade nova a confirmar no ARMSX2)
- ✅ Chunk `.mgck` real lido do disco, desenhado e colidindo
- ✅ Câmera chase anti-prédio, HUD debug/mínimo/off (Select)
- 🔨 Pad DualShock (código ligado; dirigir manual a confirmar)
- 🔨 Save no memory card (melhor esforço, sem prova)
- ⏳ Streaming contínuo via SMB no PS2 real, interiores,
  tráfego/polícia, FMV decodificando no IPU, 16:9

## Honestidade de estado
Nota visual nossa da vitrine: **~6/10** vs comercial PS2
(meta 8, quem julga é o Maicon pelo print). 90% de paridade
exige prova no PS2 real via SMB e as confirmações acima.
Só branch `main`.
