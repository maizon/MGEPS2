# Plataforma PS2

- `main.c` — programa de prova: double buffer 512x448, cubo
  texturizado girando (textura procedural enviada à VRAM), câmera e
  fog da engine, pad DualShock opcional (analógico esquerdo gira,
  triângulo para). Todos os módulos do núcleo compilam para o EE.
- `vu1_transform.vsm` — microprograma VU1 próprio de transformação;
  monta para `build/vu1_transform.o` e integra `EE_OBJS` no ELF.
  O upload para VU1 ocorre no boot; a cena habilita o caminho acelerado
  após a janela de aquecimento e mantém fallback CPU.

Pendente de prova no PCSX2/PS2 real: imagem na tela, pad lendo,
fps medido, VU1 executando, áudio SPU2, save em memory card e
leitura real de chunk por USB/DISCO/HDD.
