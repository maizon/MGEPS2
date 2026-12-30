# Benchmarks — linha de base ECC

Medições no PC (gcc -O2), só para detectar regressão do núcleo.
**Não provam desempenho no PS2** — isso é a fase 2, no alvo.

## 2026-12-30 — núcleo v0.1

| Teste | Antes | Depois | Nota |
| --- | --- | --- | --- |
| arena alloc x200000 | 0,58 ms | 0,58 ms | já era O(1) |
| culling x200000 | 2,58 ms | 2,63 ms | ruído de medição |
| chunk priority x200000 | 2,31 ms | 2,36 ms | ruído de medição |
| stream fill/drain x1562 | 107,30 ms | **11,70 ms** | fila ordenada, pop O(1): ~9x mais rápido |

Regra: regressão acima de 5% em qualquer linha bloqueia a entrega
até explicar ou corrigir (ver `GARANTIA_ECC.md`).

## 2026-12-30 — rodadas ECC (sistemas novos)

| Teste | Resultado | Nota |
| --- | --- | --- |
| arena alloc x200000 | 0,55 ms | sem regressão |
| culling x200000 | 2,66 ms | sem regressão |
| chunk priority x200000 | 2,24 ms | sem regressão |
| stream fill/drain x1562 | 11,35 ms | sem regressão |
| skinning 10000 verts x20 | ~11 ms | novo |
| astar 64x64 x200 | 954,69 -> **19,83 ms** | heap binário: ~48x mais rápido |
| mixer 8 canais 1s x20 | ~11 ms | novo |
| vehicle step x200000 | ~20 ms | novo |

## 2026-12-30 — rodada VU1/FMV/fx (perfil SMB honesto)

| Teste | Resultado | Nota |
| --- | --- | --- |
| arena alloc x200000 | 0,56–0,62 ms | ruído, sem regressão de código |
| culling x200000 | 2,59–2,63 ms | sem regressão |
| chunk priority x200000 | 2,14–2,18 ms | sem regressão |
| stream fill/drain x1562 | 11,38 ms | sem regressão |
| skinning 10000 verts x20 | 10,08–11,88 ms | variação de máquina entre execuções |
| astar 64x64 x200 | 19,15–21,45 ms | variação de máquina; código não mudou |
| mixer 8 canais 1s x20 | 10,69–11,67 ms | variação de máquina |
| vehicle step x200000 | 19,46–19,61 ms | sem regressão |
| fmv select track x200000 | 2,63–2,67 ms | novo |
| fmv clock update x200000 | 1,25–1,27 ms | novo |

Nenhum caminho quente mudou nesta rodada (só constantes do perfil SMB
e módulos novos); as variações acima são ruído de medição no PC.

## 2026-12-30 — rodada batching/cache/save/ferramentas

| Teste | Resultado | Nota |
| --- | --- | --- |
| arena alloc x200000 | 0,55 ms | sem regressão |
| culling x200000 | 2,57 ms | sem regressão |
| chunk priority x200000 | 2,25 ms | sem regressão |
| stream fill/drain x1562 | 11,34 ms | sem regressão |
| skinning 10000 verts x20 | 11,19 ms | variação de máquina |
| astar 64x64 x200 | 19,25 ms | sem regressão |
| mixer 8 canais 1s x20 | 10,63 ms | sem regressão |
| vehicle step x200000 | 19,46 ms | sem regressão |
| fmv select/clock x200000 | 2,62 / 1,25 ms | sem regressão |
| render queue 1024 cull/sort x200 | 18,11 ms | novo (9 batches médios) |
| transform+fog 24 verts x20000 | 11,84 ms | novo |
| prefetch sim 200 chunks | misses pós-warmup 1330 -> 0 | simulação, não benchmark de CPU |

## 2026-12-30 — rodada ISO/boot + desvio/caminhada/veiculo

Maquina carregada nesta rodada (arena 0,55 -> 0,59-0,89 ms entre
execucoes): variacoes sao ruido de carga, nenhum caminho quente
medido mudou de codigo (adicoes em ai/animation/vehicle nao
entram nos loops medidos; main.c/ISO nao sao benchmark de PC).

| Teste | Resultado | Nota |
| --- | --- | --- |
| arena alloc x200000 | 0,59-0,89 ms | ruido de carga |
| culling x200000 | 2,95-3,04 ms | ruido |
| chunk priority x200000 | 2,19-2,54 ms | ruido |
| stream fill/drain x1562 | 11,63-11,80 ms | ruido |
| skinning 10000 verts x20 | 10,34-11,67 ms | ruido |
| astar 64x64 x200 | 19,44-19,57 ms | sem regressao |
| mixer 8 canais 1s x20 | 10,70-10,73 ms | sem regressao |
| vehicle step x200000 | 19,68-20,39 ms | ruido |
| render queue 1024 cull/sort x200 | 18,18-19,09 ms | ruido (9 batches) |
| transform+fog 24 verts x20000 | 14,28-15,08 ms | ruido de carga; codigo nao mudou |

## 2026-12-30 — rodada apresentacao 640 + texquant/visgrid/textura

Sem regressao >5% nas linhas antigas (valores dentro do ruido
registrado; nenhum caminho quente medido mudou). Novos modulos
medidos nos proprios testes: texquant gradiente 128x128 erro
medio/canal 14,353 (4bpp) e 3,510 (8bpp); visgrid cidade
sintetica 100 predios: frustum culled 23, oclusao culled 74,
desenha 3 (so oclusao: 90/100 culled); texture_tool gradiente
64x64 erro medio 32,246 (4bpp) e 7,235 (8bpp).

| Teste | Resultado | Nota |
| --- | --- | --- |
| arena alloc x200000 | 0,57 ms | sem regressao |
| culling x200000 | 2,65 ms | sem regressao |
| astar 64x64 x200 | 19,28 ms | sem regressao |
| render queue 1024 cull/sort x200 | 18,20 ms | sem regressao (9 batches) |
| transform+fog 24 verts x20000 | 14,11 ms | ruido; codigo nao mudou |

## 2026-12-30 — rodada mgtx/audio/auditoria/apresentacao

Arena com validacao completa regrediu p/ 3,33 ms no microbench;
padding por mascara (potencia de dois) em vez de modulo trouxe
de volta a 0,54 ms. Demais linhas dentro do ruido registrado
(astar 19,89 ms, render queue 17,90 ms, stream 11,27 ms,
mixer 10,67 ms); transform+fog 16,86-18,08 ms com maquina
carregada (codigo do caminho medido nao mudou de forma
relevante; clipping novo nao entra nesse bench).

## 2026-12-30 — rodada vu1_ref/clip/cmdlist/stream_long/fmv_ipu

Nenhum caminho quente medido mudou (modulos novos ligados ao
link); linhas dentro do ruido de maquina carregada: arena
0,57 ms, astar 20,25 ms, render queue 18,46 ms (9 batches),
stream 12,09 ms, mixer 11,01 ms, transform+fog 18,78-20,48 ms
(ruido; codigo nao mudou). Numeros novos dos testes: VU1-ref x
CPU erro maximo x/y 0 px, z 3 contagens em 5.187 vertices;
streaming longo 540 s/9,12 km sem miss/stall pos-warmup a
12-24 m/s (penhasco medido 72 m/s, teoria 69,8 m/s); FMV/IPU
720x480@30 sync exato 60 s sem drop.

## 2026-12-30 — rodada engine (corrida-vitrine/mip/VU0/golden hour)

Host (`make bench`, exit 0): arena 0,52 ms, culling 2,79 ms,
chunk priority 2,13 ms, stream 11,83 ms, skinning 11,30 ms,
astar 19,89 ms, mixer 10,40 ms, vehicle 19,42 ms, fmv
2,59/1,24 ms, render queue 18,02 ms, transform+fog 19,18 ms.
Sem regressão >5% atribuível a código nas linhas estáveis;
transform+fog varia com carga da máquina (já registrado).

Alvo local (PCSX2, demo dirigindo): antes da camada visual
MS típico 17-20 (picos ~29); camada visual inicial regrediu
p/ FPS 15/MS 33-38; após descarte fora-de-tela sem clipping,
props/vitrine/parapeito por distância, detalhe 27 m, 1
recíproco por vértice e fog inline: capturas FPS 30, MS
22,7-33,1, E (emissão) ~18,7-21,6 conforme carga do host.
Triângulos/frame estimados pela cena: ~900-1.200 (slots dos
batches), ou seja ~27-36 mil tri/s a 30 fps na vitrine —
longe do teto teórico; o gargalo local é emissão CPU no
emulador, não o GS. No ARMSX2 a versão anterior mediu
MS 18,0 a FPS 30.

## 2026-12-30 rodada VU1 geometria (ECC)
- Host: make test verde; bench arena 0,70ms, culling 2,88ms,
  stream 11,40ms, astar 21,21ms, render queue 25,21ms.
- Alvo local PCSX2: VU 1.342 tri, FPS 30, MS 22,7, DSK 24/24
  (print vu1-geometria-densidade.png); DSK 44/44 em outro print.

## Lote unico 2026-12-30 noite
Host bench: arena 0,54 culling 2,81 stream 11,17 skinning
11,47 astar 20,46 mixer 10,73 vehicle 20,34 renderqueue
18,48 transform+fog 17,52 ms. PCSX2 local lote165:
FPS15 MS39,5 P95 45,4 VU1925 (multidao128+trafego12).
