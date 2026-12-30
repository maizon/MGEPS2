# Paridade 100% — o que "totalmente capaz" significa em números

Cada sistema tem peso. Lógica testada no PC vale metade do peso;
a outra metade só entra com prova no alvo (PCSX2 e PS2 real).
Sem prova, não conta. É a regra ECC da casa.

| Sistema | Peso | Pontos | Estado em 2026-12-30 | Prova que falta |
| --- | ---: | ---: | --- | --- |
| Renderer GS/VU1 (DMA, texturas, fog, luz) | 20 | 5,0 | ELF double buffer, cubo texturizado, fog CPU, VU1 monta (não ligado) | Rodar no PCSX2/PS2, VU1 executando, fps medido |
| Streaming de mundo (chunks, LOD, mídia) | 15 | 6,5 | Formato .mgck + checksum, perfis USB/SMB/HDD, simulador, fila/LOD | Leitura real no alvo sem travar o frame |
| Colisão e física | 10 | 4,5 | AABB/esfera/raio, personagem com pulo/parede/natação testados | Colisão em cena no alvo |
| Entidades e IA (pedestres, tráfego, polícia) | 10 | 4,5 | Pool, A* com heap, agente, pedestre, VM de missões | Agentes em cena no alvo, polícia |
| Animação (esqueleto, skinning, blend) | 8 | 3,5 | Quaternion/slerp, pose blend, skinning CPU testados | Personagem animado no alvo |
| Veículos (dirigibilidade, dano) | 8 | 3,5 | Arcade completo: drift, dano por zona, peças | Veículo dirigível no alvo |
| Áudio (streaming, SFX, rádio) | 6 | 2,5 | Mixer 16 canais + ring de streaming testados | SPU2/audsrv tocando no alvo |
| Câmera e culling | 5 | 2,5 | Matrizes, frustum, projeção — usados no ELF | Câmera livre no alvo |
| Memória e VRAM | 5 | 2,5 | Arena + alocador de VRAM testados | Orçamento em cena real |
| Input | 4 | 2,0 | Estado abstrato + pad no ELF (não provado) | DualShock lido no alvo |
| Ferramentas (conversor + orçamento) | 5 | 2,5 | chunk_tool gera/valida .mgck com orçamento | Converter malha externa, ISO |
| HUD, menus e save | 4 | 2,0 | Layout, radar, menu, save com checksum | HUD desenhado e memory card no alvo |

**Total honesto: ~42%** (41,5 pontos). O teto sem prova no alvo é 50%:
tudo que falta para 90% depende de rodar o ELF no PCSX2/PS2 real,
medir fps, ligar o VU1, áudio no SPU2, save no memory card e leitura
real de mídia. Nenhum percentual acima disso é honesto antes disso.
