# Paridade 100% — o que "totalmente capaz" significa em números

Cada sistema tem peso. Lógica testada no PC vale metade do peso;
a outra metade só entra com prova no alvo (PCSX2 e PS2 real).
Sem prova, não conta. É a regra ECC da casa.

| Sistema | Peso | Pontos | Estado em 2026-12-30 | Prova que falta |
| --- | ---: | ---: | --- | --- |
| Renderer GS/VU1 (DMA, texturas, fog, luz) | 20 | 7,0 | ELF double buffer, cubo texturizado, VU1 ligado ao ELF (upload VIF1 + desenho VU1 com fallback CPU, só compilando), cena de mundo procedural com streaming simulado, partículas/dia-noite/cache de textura testados | VU1 executando no PCSX2/PS2, fps medido |
| Streaming de mundo (chunks, LOD, mídia) | 15 | 7,0 | Formato .mgck + checksum, perfis USB/SMB/HDD (SMB honesto: 2,75 MiB/s, raio 110 m), leitura de chunk no ELF (host:/mass:, fallback procedural), lógica FMV dentro do orçamento SMB | Leitura real no alvo via SMB sem travar o frame |
| Colisão e física | 10 | 4,5 | AABB/esfera/raio, personagem com pulo/parede/natação testados | Colisão em cena no alvo |
| Entidades e IA (pedestres, tráfego, polícia) | 10 | 4,5 | Pool, A* com heap, agente, pedestre, VM de missões | Agentes em cena no alvo, polícia |
| Animação (esqueleto, skinning, blend) | 8 | 3,5 | Quaternion/slerp, pose blend, skinning CPU testados | Personagem animado no alvo |
| Veículos (dirigibilidade, dano) | 8 | 3,5 | Arcade completo: drift, dano por zona, peças | Veículo dirigível no alvo |
| Áudio (streaming, SFX, rádio) | 6 | 3,0 | Mixer 16 canais + ring testados; audsrv/SPU2 ligado ao ELF (tom gerado, melhor esforço, só compilando) | Som tocando no alvo |
| Câmera e culling | 5 | 2,5 | Matrizes, frustum, projeção — usados no ELF | Câmera livre no alvo |
| Memória e VRAM | 5 | 2,5 | Arena + alocador de VRAM testados | Orçamento em cena real |
| Input | 4 | 2,0 | Estado abstrato + pad no ELF (não provado) | DualShock lido no alvo |
| Ferramentas (conversor + orçamento) | 5 | 3,0 | chunk_tool gera/valida .mgck, converte OBJ, orçamento | Texturas, ISO |
| HUD, menus e save | 4 | 2,0 | Layout, radar, menu, save com checksum; profiler na tela no ELF (fps/ms/status, só compilando) | Overlay e memory card provados no alvo |

**Total honesto: ~45%** (45,0 pontos). O teto sem prova no alvo é 50%:
tudo que falta para 90% depende de rodar o ELF no PCSX2/PS2 real
(o patrão roda via SMB) e provar VU1 executando, fps, áudio no
SPU2, save no memory card e leitura real de chunk/FMV. Nenhum percentual acima disso é honesto antes disso.
