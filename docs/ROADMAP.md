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


## Fase 3.1 — Consolidação arquitetural (em andamento)

A auditoria de 2026-12-31 identificou que já existem fila de renderização,
malhas indexadas no núcleo, coletores EE por material, staging VU1 em
double-buffer e fallback CPU. Portanto, a Fase 3 original não descreve
corretamente todo o código existente: ela mistura recursos implementados
no núcleo com validações ainda pendentes na plataforma.

- [x] Documentar o contrato EE/VU0/VU1/VIF1/DMA/GIF/GS e os limites atuais.
- [x] Definir critérios separados para implementado, compilado, testado no
  host, executado no emulador e validado no PS2 real.
- [ ] Instrumentar e eliminar drops/overflows de geometria.
- [ ] Validar clipping nos seis planos e paridade CPU/VU1 em limites.
- [ ] Auditar fences e lifetime dos buffers VIF1/DMA/GIF.
- [ ] Integrar comandos de draw e geometria residente sem remover o caminho
  atual antes de existir paridade visual.
- [ ] Consolidar cache/evicção de VRAM com referências seguras.
- [ ] Medir EE, VU0, VU1, DMA, GIF e GS separadamente no alvo.

Especificação: [ARQUITETURA_RENDERER_PS2.md](ARQUITETURA_RENDERER_PS2.md).

**Gate:** CI verde comprova compilação/testes automatizados, não comprova
correção visual no console. Nenhum item de renderer será declarado validado
no hardware sem captura e métricas de PCSX2/PS2 real.
