# Paridade 100% — o que "totalmente capaz" significa em números

Cada sistema tem peso. Lógica testada no PC vale metade do peso;
a outra metade só entra com prova no alvo (PCSX2 e PS2 real).
Sem prova, não conta. É a regra ECC da casa.

| Sistema | Peso | Pontos | Estado em 2026-12-30 | Prova que falta |
| --- | ---: | ---: | --- | --- |
| Renderer GS/VU1 (DMA, texturas, fog, luz) | 20 | 10,0 | ELF double buffer, cubo texturizado, VU1 ligado ao ELF (fallback CPU, só compilando), batching por material/textura + cull por distância + transparentes longe→perto testados, malha genérica (caixa/cilindro) e transform+fog por vértice testados, mundo procedural com pedestres/veículo/torre no ELF, partículas/dia-noite/cache de textura, frustum culling por prédio com contador DRAW/CULL no ELF, boot com estágios visíveis; log ARMSX2 2026-12-30: ELF executando a 59,3 fps no alvo (EE 68%, GS 8%, VU 0%) mas tela preta = apresentação, não trava; correção diagnóstica 640×448 + etapas coloridas tela cheia (vermelho 2 s) aguardando foto; texquant (median-cut 4bpp/8bpp, 52 checks) e visgrid (oclusão conservadora, 262 checks, cidade 100 prédios: desenha 3) testados e ligados ao ELF; leitor .mgtx C (499 checks + cruzada C×Python) com textura 4bpp via CLUT no ELF (fallback RGBA), clipping near/far ligado no emissor, RGBAQ VU1 corrigido (float→inteiro), variantes mínimas de apresentação 640x512/32 e 512x448/16+depth24 aguardando foto; modelo de referência VU1 em C comparado ao CPU no host (31.566 checks, erro x/y 0 px, z 3 contagens — equivalência numérica, não prova no alvo), clipping genérico Sutherland-Hodgman + command lists duplas com troca só no vblank testados (268 checks, ainda não ligados aos emissores/DMA do ELF) | VU1 executando no PCSX2/PS2, fps medido |
| Streaming de mundo (chunks, LOD, mídia) | 15 | 7,5 | Formato .mgck + checksum, perfis USB/SMB/HDD (SMB honesto: 2,75 MiB/s, raio 110 m), cache LRU com pinned + prefetch preditivo + scheduler por frame testados (simulação 200 chunks: misses após warmup 1330→0), leitura de chunk no ELF (host:/mass:), lógica FMV no orçamento SMB; simulação longa 540 s/9,12 km sem miss/stall pós-warmup a 12-24 m/s, penhasco medido a 72 m/s (teoria 69,8), teleporte recupera em 4,8 s; modelo executável FMV/IPU (orçamento/estados, não decoder) 720x480@30 sync exato 60 s | Leitura real no alvo via SMB sem travar o frame |
| Colisão e física | 10 | 5,0 | AABB/esfera/raio, personagem com pulo/parede/natação testados, colisão ativa da câmera com prédios no ELF (só compilando) | Colisão em cena no alvo |
| Entidades e IA (pedestres, tráfego, polícia) | 10 | 5,0 | Pool, A* com heap, agente, pedestre, VM de missões, desvio de obstáculos dinâmicos (prédio/veículo em movimento) testado sem colidir, pedestres desviando no ELF | Agentes em cena no alvo, polícia |
| Animação (esqueleto, skinning, blend) | 8 | 4,0 | Quaternion/slerp, pose blend, skinning CPU e ciclo de caminhada procedural (11 ossos) testados; personagem articulado andando no ELF | Personagem animado no alvo |
| Veículos (dirigibilidade, dano) | 8 | 4,0 | Arcade completo: drift, dano por zona, peças, entrar/dirigir/sair testados; Triângulo entra/dirige no ELF | Veículo dirigível no alvo |
| Áudio (streaming, SFX, rádio) | 6 | 3,0 | Mixer 16 canais com prioridade/roubo + ring + stream pump testados; audsrv/SPU2 ligado ao ELF (tom gerado, melhor esforço, só compilando) | Som tocando no alvo |
| Câmera e culling | 5 | 2,5 | Matrizes, frustum, projeção — usados no ELF | Câmera livre no alvo |
| Memória e VRAM | 5 | 2,5 | Arena + alocador de VRAM testados | Orçamento em cena real |
| Input | 4 | 2,0 | Estado abstrato + pad no ELF (não provado) | DualShock lido no alvo |
| Ferramentas (conversor + orçamento) | 5 | 5,0 | chunk_tool gera/valida .mgck (check estrutural: índices/NaN/seções), converte OBJ, --budget com limites configuráveis e saída de erro, --report de cena com streaming por mídia; 12 testes Python + prova cruzada C×Python, make_iso.py (ISO9660 só stdlib, 135 verificações) — ISO deu boot e executou no ARMSX2; texture_tool.py PPM/PGM→.mgtx 4bpp/8bpp/rgba32 com --check/--report VRAM+erro (12 testes) | Leitor .mgtx no C; cena apresentando no alvo |
| HUD, menus e save | 4 | 2,0 | Layout, radar, menu, save v1 + estado do mundo completo (900 B, entidades/inventário/veículo, slots rotativos, corrupção rejeitada) testados; profiler na tela no ELF (só compilando) | Overlay e memory card provados no alvo |

**Total honesto: ~52,5%** (52,5 pontos; era 52,0). Prova de alvo
em 2026-12-30 (log ARMSX2): ISO reconhecida, ELF executando a
59,3 fps — execução provada; cena visível ainda não (tela preta
= apresentação), por isso nenhum ponto de cena/VU1/áudio entrou.
Tela preta persistiu a 640×448; variantes mínimas de
apresentação + feeder de áudio corrigido aguardando foto/som
do Maicon (docs/ISO_BOOT.md). Teto sem cena visível no alvo:
~52,5% atingido; robustez da auditoria não infla capacidade. Tudo que falta para 90% depende de
provar no PCSX2/PS2 real: cena apresentando, VU1 executando, fps,
áudio no SPU2, save no memory card e leitura real de chunk/FMV.
Nenhum percentual acima disso é honesto antes disso.
