# Roadmap

## Fase 1 — Núcleo (feito na v0.1)
- [x] Arena allocator
- [x] Matemática 3D + frustum culling
- [x] Grade de chunks + LOD
- [x] Fila de streaming com prioridade
- [x] Testes no PC

## Fase 2 — Plataforma PS2
- [x] Instalar/configurar toolchain PS2SDK
- [x] ELF mínimo que abre vídeo e desenha um triângulo (GS)
- [x] Cubo via VU1 + DMA ligado ao ELF (execução só prova no alvo)
- [x] Controle (pad) e profiler/texto de debug na tela (só compilando)
- [ ] Medir tempo de frame no hardware/emulador

## Fase 3 — Renderer
- [ ] Batches de vértices em formato próprio
- [ ] Texturas paletizadas 4/8 bpp + upload para VRAM
- [ ] Fog por vértice, cor de vértice (luz assada)
- [x] Câmera livre + cubo texturizado girando

## Fase 4 — Mundo
- [x] Conversor de assets (Python) com formato próprio (.mgck, OBJ)
- [ ] Chunks com 2 LODs + colisão simples
- [ ] Streaming assíncrono (disco/SMB/USB via OPL)
- [ ] Mapa de teste original: um bairro pequeno e denso

## Fase 5 — Jogo
- [ ] Personagem + câmera em terceira pessoa
- [ ] Objetos interativos / veículo simples
- [x] HUD/radar, menu (lógica), save no memory card (só compilando)
- [ ] Áudio: efeitos + música em streaming

## Futuro registrado (2026-12-30, ordem do Maicon)
- Boneco a pé: andar, pular e bater (combate corpo a corpo), com animações próprias. Entrar depois do mapa grande/relevo provados no alvo, um sistema por lote, sem quebrar a base.
