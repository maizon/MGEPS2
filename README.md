# MAIZON GAME ENGINE PS2 (MGEPS2)

Engine 3D original para PlayStation 2, escrita em C, pensada para um jogo
de mundo pequeno e denso com visual forte dentro dos limites do hardware:
32 MB de RAM, 4 MB de VRAM e leitura lenta (USB/SMB/disco).

**Meta de capacidade:** paridade funcional com engines homebrew de mundo
aberto de PS2 — renderer VU1/GS, streaming por chunks, LOD, colisão,
personagens animados, veículos, áudio em streaming, interiores, HUD/menus
e save — **e um pouco mais**: perfis de streaming por mídia (USB/SMB/HDD),
textura com mipmap seletivo, profiler na tela e conversor de assets com
relatório de orçamento. A lista completa e honesta do que já existe e do
que falta está em `docs/CAPACIDADES.md`.

## Escopo agora: só a engine

Ainda não temos o jogo, então **nada de assets nem conteúdo por enquanto**.
O trabalho é polir a MGEPS2 até ela ser totalmente capaz, provando cada
sistema com geometria de teste gerada por código. Jogo e assets vêm depois.

## Regra de ouro: sem cópia

Este projeto estuda *conceitos* de engines homebrew de PS2 (streaming por
chunks, LOD, culling, luz assada, orçamento de memória) e implementa tudo
do zero, com código, formatos e assets próprios. Nada de código, texto ou
asset de outro projeto entra aqui.

## Estado atual (v0.1 — núcleo)

- `include/mgeps2/arena.h` — alocador arena (bump) com alinhamento e estatísticas.
- `include/mgeps2/math3d.h` — vetores, AABB e teste de frustum para culling.
- `include/mgeps2/chunk.h` — grade de chunks do mundo e seleção de LOD.
- `include/mgeps2/stream.h` — fila de pedidos de streaming com prioridade e deduplicação.
- `tests/test_core.c` — testes do núcleo, compiláveis no PC.

Ainda **não** roda no PS2: falta a camada de plataforma (PS2SDK, GS, VU1,
controle, áudio). Isso é a próxima fase, ver `docs/ROADMAP.md`.

## Testar no PC

```sh
make test
```

## Fases

1. Núcleo portátil (este passo) — memória, matemática, chunks, streaming.
2. Toolchain PS2SDK + primeiro triângulo no GS via VU1.
3. Renderer: batches, texturas paletizadas, fog, luz assada.
4. Mundo: chunks com LOD, colisão simples, streaming de disco/SMB.
5. Jogo: personagem, câmera, veículos/objetos, HUD, áudio.
