# MGEPS2 — capacidades alvo

Meta: **totalmente capaz** como uma engine homebrew de mundo aberto de PS2
**e um pouco mais**, sem copiar código nem asset de ninguém.

Legenda: ✅ feito · 🔨 em construção · ⏳ planejado

## Núcleo
- ✅ Arena allocator com teto e estatísticas
- ✅ Matemática 3D + frustum culling
- ✅ Grade de chunks + seleção de LOD
- ✅ Fila de streaming com prioridade e deduplicação
- ⏳ Sistema de entidades/componentes enxuto
- ⏳ Profiler na tela (tempo de frame, VRAM, fila de streaming) ← extra

## Plataforma PS2
- ⏳ Vídeo GS (NTSC/PAL, 4:3 e 16:9)
- ⏳ Renderer VU1 + DMA (batches prontos, sem conversão por frame)
- ⏳ Controle DualShock (analógico, vibração)
- ⏳ Áudio SPU2: efeitos + música/voz em streaming
- ⏳ Save no memory card
- ⏳ Leitura via disco, USB, SMB e HDD (OPL)

## Gráficos
- ⏳ Texturas paletizadas 4/8 bpp com cache de VRAM
- ⏳ Mipmap seletivo nos materiais que tremem ao longe ← extra
- ⏳ Luz e sombra assadas + ciclo dia/noite
- ⏳ Fog, céu, nuvens, chuva e efeitos de tela (glow, blend)
- ⏳ Partículas (fumaça, faísca, poeira, água)
- ⏳ LOD com transição suave e distância ajustável
- ⏳ Perfis de qualidade por mídia: USB / SMB / HDD ← extra

## Mundo e gameplay
- ⏳ Streaming preditivo por direção e velocidade
- ⏳ Colisão de mundo separada da malha visual
- ⏳ Personagem em terceira pessoa com animação por ossos
- ⏳ Pedestres/IA simples e tráfego
- ⏳ Veículos com física arcade, dano visual e faróis
- ⏳ Interiores carregados sob demanda
- ⏳ Missões por script de dados (sem recompilar a engine)
- ⏳ HUD, radar/mapa, menus e pausa

## Ferramentas (PC)
- ⏳ Conversor de assets original (modelos, texturas, colisão, áudio)
- ⏳ Relatório de orçamento: RAM/VRAM/tempo estimado por chunk ← extra
- ⏳ Validador de mundo (buracos, chunk pesado demais, textura estourada)
- ⏳ Build de ISO pronta para OPL/PCSX2

## Honestidade de estado

Hoje a MGEPS2 é o **núcleo v0.1 testado no PC**. "Totalmente capaz" é a
meta escrita acima, fase a fase no `ROADMAP.md` — não uma promessa de que
já roda um mundo aberto. Cada item só vira ✅ com teste rodando.
