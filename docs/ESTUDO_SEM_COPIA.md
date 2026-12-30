# Estudo sem cópia — princípios que vamos usar

Estudamos como engines homebrew de PS2 resolvem o problema e escrevemos a
nossa solução. Conceito não tem dono; código e asset têm. Regras:

1. Não copiar código, comentários, nomes internos nem formatos de arquivo
   de outro projeto.
2. Não usar asset de jogo comercial. Mundo, modelos, texturas e sons serão
   originais ou de licença livre registrada.
3. Cada decisão técnica aqui precisa ter justificativa nossa, medida no
   nosso orçamento.

## Princípios aprendidos (e como aplicamos diferente)

- **O gargalo é leitura, não desenho.** USB fica perto de 1 MB/s; SMB é
  melhor, mas varia. Nossa resposta: mundo menor e denso, streaming
  preditivo pela direção do jogador e pedidos com prioridade
  (`stream.h`), em vez de cidade gigante.
- **Memória é orçamento, não esperança.** 32 MB de RAM e 4 MB de VRAM.
  Nossa resposta: arena allocator com teto conhecido (`arena.h`), nada de
  malloc solto durante o gameplay.
- **Desenhar menos é o maior upgrade gráfico.** Culling por frustum
  (`math3d.h`), LOD por distância (`chunk.h`) e luz/sombra assadas nos
  vértices liberam orçamento para textura e detalhe perto da câmera.
- **Textura paletizada é amiga da VRAM.** 4 bpp (16 cores) onde der,
  8 bpp seletivo no que o jogador vê de perto, mipmap nos materiais que
  tremem ao longe.
- **Formato próprio, pensado para o hardware.** O conversor de assets
  (fase 4) gera dados prontos para DMA/VU1, sem conversão em tempo real.

## Orçamento alvo (a validar medindo)

| Recurso | Teto | Uso planejado |
| --- | --- | --- |
| RAM | 32 MB | código+buffers ~6 MB, mundo em streaming ~10 MB, resto entidades/áudio |
| VRAM | 4 MB | framebuffers+depth ~1,8 MB, texturas ~2,2 MB |
| Leitura | ~1 MB/s USB, mais via SMB | projetar para 1 MB/s, SMB vira folga |
| Frame | 33 ms (30 fps) | lógica+streaming no EE, vértices no VU1, desenho no GS |
