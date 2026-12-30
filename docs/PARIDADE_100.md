# Paridade 100% — o que "totalmente capaz" significa em números

Cada sistema tem peso. Lógica testada no PC vale metade do peso;
a outra metade só entra com prova no alvo (PCSX2 e PS2 real).
Sem prova, não conta. É a regra ECC da casa.

| Sistema | Peso | Pontos | Estado em 2026-12-30 | Prova que falta |
| --- | ---: | ---: | --- | --- |
| Renderer GS/VU1 (DMA, texturas, fog, luz) | 20 | 8,0 | ELF double buffer, cubo texturizado, VU1 ligado ao ELF (fallback CPU, só compilando), batching por material/textura + cull por distância + transparentes longe→perto testados, malha genérica (caixa/cilindro) e transform+fog por vértice testados, mundo procedural com pedestres/veículo/torre no ELF, partículas/dia-noite/cache de textura | VU1 executando no PCSX2/PS2, fps medido |
| Streaming de mundo (chunks, LOD, mídia) | 15 | 7,5 | Formato .mgck + checksum, perfis USB/SMB/HDD (SMB honesto: 2,75 MiB/s, raio 110 m), cache LRU com pinned + prefetch preditivo + scheduler por frame testados (simulação 200 chunks: misses após warmup 1330→0), leitura de chunk no ELF (host:/mass:), lógica FMV no orçamento SMB | Leitura real no alvo via SMB sem travar o frame |
| Colisão e física | 10 | 5,0 | AABB/esfera/raio, personagem com pulo/parede/natação testados, colisão ativa da câmera com prédios no ELF (só compilando) | Colisão em cena no alvo |
| Entidades e IA (pedestres, tráfego, polícia) | 10 | 4,5 | Pool, A* com heap, agente, pedestre, VM de missões | Agentes em cena no alvo, polícia |
| Animação (esqueleto, skinning, blend) | 8 | 3,5 | Quaternion/slerp, pose blend, skinning CPU testados | Personagem animado no alvo |
| Veículos (dirigibilidade, dano) | 8 | 3,5 | Arcade completo: drift, dano por zona, peças | Veículo dirigível no alvo |
| Áudio (streaming, SFX, rádio) | 6 | 3,0 | Mixer 16 canais com prioridade/roubo + ring + stream pump testados; audsrv/SPU2 ligado ao ELF (tom gerado, melhor esforço, só compilando) | Som tocando no alvo |
| Câmera e culling | 5 | 2,5 | Matrizes, frustum, projeção — usados no ELF | Câmera livre no alvo |
| Memória e VRAM | 5 | 2,5 | Arena + alocador de VRAM testados | Orçamento em cena real |
| Input | 4 | 2,0 | Estado abstrato + pad no ELF (não provado) | DualShock lido no alvo |
| Ferramentas (conversor + orçamento) | 5 | 4,0 | chunk_tool gera/valida .mgck (check estrutural: índices/NaN/seções), converte OBJ, --budget com limites configuráveis e saída de erro, --report de cena com streaming por mídia; 12 testes Python + prova cruzada C×Python | Texturas, ISO |
| HUD, menus e save | 4 | 2,0 | Layout, radar, menu, save v1 + estado do mundo completo (900 B, entidades/inventário/veículo, slots rotativos, corrupção rejeitada) testados; profiler na tela no ELF (só compilando) | Overlay e memory card provados no alvo |

**Total honesto: ~48%** (48,0 pontos). O teto sem prova no alvo é ~50% (ferramentas provam no PC e passam da metade):
tudo que falta para 90% depende de rodar o ELF no PCSX2/PS2 real
(o patrão roda via SMB) e provar VU1 executando, fps, áudio no
SPU2, save no memory card e leitura real de chunk/FMV. Nenhum percentual acima disso é honesto antes disso.
