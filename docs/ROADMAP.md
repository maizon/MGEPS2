# Roadmap

## Fase 1 — Núcleo (feito na v0.1)
- [x] Arena allocator
- [x] Matemática 3D + frustum culling
- [x] Grade de chunks + LOD
- [x] Fila de streaming com prioridade
- [x] Testes no PC

## Fase 2 — Plataforma PS2
- [ ] Instalar/configurar toolchain PS2SDK
- [ ] ELF mínimo que abre vídeo e desenha um triângulo (GS)
- [ ] Mesmo triângulo via VU1 + DMA
- [ ] Controle (pad) e texto de debug na tela
- [ ] Medir tempo de frame no hardware/emulador

## Fase 3 — Renderer
- [ ] Batches de vértices em formato próprio
- [ ] Texturas paletizadas 4/8 bpp + upload para VRAM
- [ ] Fog por vértice, cor de vértice (luz assada)
- [ ] Câmera livre + cubo texturizado girando

## Fase 4 — Mundo
- [ ] Conversor de assets (Python) com formato próprio
- [ ] Chunks com 2 LODs + colisão simples
- [ ] Streaming assíncrono (disco/SMB/USB via OPL)
- [ ] Mapa de teste original: um bairro pequeno e denso

## Fase 5 — Jogo
- [ ] Personagem + câmera em terceira pessoa
- [ ] Objetos interativos / veículo simples
- [ ] HUD, menu, save no memory card
- [ ] Áudio: efeitos + música em streaming
