# Plataforma PS2

- `main.c` — programa de prova: double buffer 512x448, cubo
  texturizado girando (textura procedural enviada à VRAM), câmera e
  fog da engine, pad DualShock opcional (analógico esquerdo gira,
  triângulo para). Todos os módulos do núcleo compilam para o EE.
- `vu1_transform.vsm` — microprograma VU1 próprio de transformação;
  monta com `make -f Makefile.ps2 vu1-check`, ainda não ligado ao ELF.

Pendente de prova no PCSX2/PS2 real: imagem na tela, pad lendo,
fps medido, VU1 executando, áudio SPU2, save em memory card e
leitura real de chunk por USB/DISCO/HDD.
