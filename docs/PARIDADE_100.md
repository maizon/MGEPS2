# Paridade 100% — o que "totalmente capaz" significa em números

Cada sistema tem peso. Lógica testada no PC vale metade do peso;
a outra metade só entra com prova no alvo (PCSX2 e PS2 real).
Sem prova, não conta. É a regra ECC da casa.

| Sistema | Peso | Estado em 2026-12-30 | Prova que falta |
| --- | ---: | --- | --- |
| Renderer GS/VU1 (DMA, texturas, fog, luz) | 20 | Triângulo girando no GS compila para o EE (ELF MIPS, PS2SDK) | Rodar no PCSX2/PS2 real, textura, VU1, fps medido |
| Streaming de mundo (chunks, LOD, mídia) | 15 | Fila de prioridade + grade/LOD testados | Leitura real USB/SMB/HDD sem travar o frame |
| Colisão e física | 10 | AABB/esfera/raio/resolução XZ testados | Personagem e veículo colidindo no alvo |
| Entidades e IA (pedestres, tráfego, polícia) | 10 | Pool de entidades com handles testado | Agentes andando/dirigindo em cena de teste |
| Animação (esqueleto, skinning, blend) | 8 | 0 | Personagem de teste animado no alvo |
| Veículos (dirigibilidade, dano) | 8 | 0 | Veículo de teste dirigível no alvo |
| Áudio (streaming, SFX, rádio) | 6 | 0 | Áudio em streaming sem engasgar |
| Câmera e culling | 5 | Matrizes, frustum e culling testados | Câmera livre em cena de teste no alvo |
| Memória e VRAM | 5 | Arena + alocador de VRAM testados | Orçamento fechando em cena real |
| Input | 4 | Estado abstrato, bordas e zona morta testados | DualShock real lido no alvo |
| Ferramentas (conversor + orçamento) | 5 | 0 | Converter malha de teste e gerar chunk válido |
| HUD, menus e save | 4 | 0 | HUD desenhado e save em memory card |

**Total honesto hoje: ~9%.** O caminho até 100% é a ordem da tabela de
cima para baixo, começando pelo renderer: sem ele, nada do resto aparece
na tela do PS2.
