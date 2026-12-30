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

Não estamos fazendo jogo de carro: o carrinho/cidade são **cena de
teste e vitrine** da capacidade visual da engine. Assets só com
licença livre registrada em `docs/ASSETS.md` (hoje: tudo procedural
próprio). Meta visual da vitrine: nota 8/10 vs comercial PS2.

## Regra de ouro: sem cópia

Este projeto estuda *conceitos* de engines homebrew de PS2 (streaming por
chunks, LOD, culling, luz assada, orçamento de memória) e implementa tudo
do zero, com código, formatos e assets próprios. Nada de código, texto ou
asset de outro projeto entra aqui.

## Estado atual (rodadas ECC 2026-12-30 — ~73% honesto)

Sistemas com lógica testada no PC (make test, 11 binários de teste C
+ suíte Python da ferramenta) e compilando para o EE do PS2 junto do
ELF (24 módulos do núcleo + microprograma VU1 + audsrv embutido,
~2,0 MB):

- Núcleo: arena, matemática 3D, câmera/frustum, chunks/LOD, streaming,
  colisão, fila de desenho, VRAM, input, profiler, entidades, malha/fog.
- Mundo: formato binário próprio de chunk (.mgck, checksum, perfis
  USB/SMB/HDD), cache LRU com prefetch preditivo e scheduler por
  frame + conversor `tools/chunk_tool.py` com --budget/--report e
  validação estrutural.
- Gameplay: animação (esqueleto, blend, skinning CPU), veículo arcade
  com dano, personagem a pé (pulo, parede, natação), IA com A* (heap),
  VM de bytecode de missões, mixer de áudio, save com checksum, HUD/radar.
- Simulação de mundo integrada em `tests/test_world.c` provando os
  sistemas juntos.
- PS2: ELF com double buffer 512x448, mundo procedural com pedestres,
  veículo em circuito, torre de malha genérica e colisão ativa da
  câmera com prédios, cubo texturizado via VU1 (fallback CPU no
  Quadrado), leitura de chunk .mgck real (host:/mass:), áudio
  audsrv/SPU2 melhor esforço, profiler na tela, pad e save.
- Cutscenes: lógica de player FMV testada (faixa de bitrate dentro do
  orçamento SMB de ~2,75 MiB/s, buffer, skip, sincronia) e plano em
  `docs/FMV_CUTSCENES.md`; decodificação é IPU no alvo.

**Honestidade:** ~73% pela tabela de `docs/PARIDADE_100.md`, com cena
provada no PCSX2 local e no ARMSX2. Nota visual nossa ~6/10 (meta 8).
90% exige PS2 real via SMB e confirmações de pad/áudio/save.

## Testar no PC

```sh
make test    # 11 binários C + suíte Python + prova cruzada C x Python
make bench   # benchmark ECC (regressão > 5% bloqueia)
```

## Compilar para o PS2

```sh
export PS2DEV=$HOME/workspace/toolchains/ps2dev
export PS2SDK=$PS2DEV/ps2sdk
export PATH=$PATH:$PS2DEV/ee/bin:$PS2DEV/dvp/bin:$PS2SDK/bin
make -f Makefile.ps2            # build/mgeps2.elf
make -f Makefile.ps2 vu1-check  # monta o microprograma VU1 (já ligado ao ELF)
```

## Fases

1. Núcleo portátil (este passo) — memória, matemática, chunks, streaming.
2. Toolchain PS2SDK + primeiro triângulo no GS via VU1.
3. Renderer: batches, texturas paletizadas, fog, luz assada.
4. Mundo: chunks com LOD, colisão simples, streaming de disco/SMB.
5. Jogo: personagem, câmera, veículos/objetos, HUD, áudio.
