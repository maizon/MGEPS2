# REBIRTH Roadmap — lista completa de construção da engine

Ordem do Maicon (2026-12-31 11:55): "A rebirth vai renascer e
seguir todos os passos pra criar uma engine, uma lista
completa". Roteiro oficial, em ordem, sem pular etapa. Nenhum
item é "provado" sem print/métrica/teste. Legacy/0488 e
b11c23a (era prédios sã) são referências; lote99 nunca se
repete (um sistema por lote, prova no alvo entre lotes).
Validação obrigatória: mundo aberto real (feedback 11:54),
não só cena congelada. REGRA 12:08: sombras/efeitos
DESLIGADOS, compatibilidade primeiro; beleza/desempenho
depois, efeitos voltam um por um provados (passos 9/10/14
suspensos até a base equivaler).

| # | Passo | Estado | Evidência |
|---|---|---|---|
| 1 | Fundação/contratos (vértice, materiais, orçamento RAM/eDRAM, engine×demo) | em curso | include/mgeps2/rebirth.h (contrato geométrico, coletor sem perda silenciosa); orçamento a formalizar |
| 2 | Matemática (vetores/matrizes/quaternions, frustum, projeção) | em curso | math3d + vu1_ref existentes; dot/fog corrigidos 0488 |
| 3 | Câmera | pendente | legacy funciona; refazer com contrato |
| 4 | Clipping completo (near/far/guard-band + interpolação) | em curso | src/rebirth.c rb_clip_triangle + test_rebirth verde |
| 5 | Coletores/culling (frustum, setores, LOD, instancing) | pendente | coletores legacy mapeados (frente A) |
| 6 | Microprograma VU1 novo (transform/Gouraud/fog/ADC, liveness ACC) | em curso | especificação frente B; bugs latentes VF00.w/alpha129/fcand mapeados |
| 7 | VIF/DMA/GIF PATH1/2/3 | pendente | sincronização legacy provada (MSKPATH3/FLUSHA/TTE) |
| 8 | Estados GS e VRAM (texturas/CLUT/atlas/cache) | em curso | contrato alpha-FB céu 127 (RB2, sem mudança de imagem) |
| 9 | Iluminação (ambiente/difuso/fog/alpha/glow) | em curso | rb_shade_rgb/rb_fog_factor = fórmula CPU; 0488 MAE 7,30 |
| 10 | Sombras | em curso | divergência mundo aberto localizada: blobs escuros só VU1 (labow MAE até 9,8) |
| 11 | Transparência/ordenação | em curso | rb_batch_sort_transparent + teste |
| 12 | Terreno/mapas sobre base sã b11c23a (um sistema por lote) | em curso | arqueologia frente D/E |
| 13 | Modelos/animação/personagem | pendente | strip/modelo legacy funciona |
| 14 | Partículas/efeitos | pendente | glow/smoke legacy |
| 15 | HUD/UI | pendente | legacy funciona |
| 16 | Laboratório visual + métricas CPU×VU1 mundo aberto | em curso | EQUIV=2 lab mundo aberto 12 cenas (labow_*), matriz 22 cenas frente C |
| 17 | Performance instrumentada e otimização por gargalo | pendente | rb_frame_percentile; aparelho Maicon VU 29,98 vs CPU 19,99 FPS |
| 18 | Streaming/chunks/mundo aberto | pendente | nunca repetir lote99 |
| 19 | Testes host/contrato/regressão | em curso | test_rebirth/test_vu1_ref/test_clip_cmdlist verdes |
| 20 | Build ISO OPL, push main, relatório | em curso | 0488 pushado d9eb0f0; REBIRTH aguardando marco |

Atualizar a cada lote com evidência (print/métrica/teste).
