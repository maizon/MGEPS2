# VU1 Equivalence Report — MGEPS2

Registro persistente da missão de equivalência visual CPU × VU1.
CPU é a referência visual. Build/compilação não conta como progresso:
só entra como avanço o que tiver hipótese, teste e evidência.

## Estado inicial auditado (2026-12-31)

- Base local inicial: build 0476, commit `ee09066`.
- Head do GitHub ao iniciar a missão: `9315036`
  ("Stabilize VU1 rendering with CPU alpha and 60 Hz target"),
  commit do segundo engenheiro (ChatGPT) sobre `ee09066`.
  Diff lido integralmente antes de sincronizar:
  - alpha/sombra/glow saem do loop alpha VU1 e ficam no EE
    (fog + clipping completos, sem ADC kill de disco);
  - geometria opaca continua na VU1;
  - sombras de contato desligadas por padrão (menu religa);
  - alvo padrão 60 Hz e governador de qualidade em 16,67 ms.
  Veredito: melhoria alinhada ao perfil de degradação inteligente,
  sem regresso conhecido no diff. Local sincronizado com backup em
  `mgeps2-provas/vu1-equivalencia/backup-pre-931/`.
- Cena: Low Poly Forest (~94×96 m), spawn (-12,-12), yaw 0.
- Não existia nenhum print CPU nas provas: todos os prints locais
  rodaram com VU ligado (default) e captura por relógio de parede.
  Sem par CPU/VU da mesma cena, paridade nunca foi medida.

## Causas conhecidas da divergência CPU × VU1

1. **Clipping**: CPU recorta geometricamente nos 6 planos
   (Sutherland-Hodgman, `src/clip.c`); VU1 mata o triângulo inteiro
   via ADC kill fora da guarda escalada (x·0,6 / y·0,45 / z·0,9,
   `vu1_transform.vsm`). O EE roteia triângulo cruzando a guarda
   para clipping CPU (`main.c`, guarda com cz), e o skip-guard só
   entra com esfera inteira no frustum (raios conferidos contra a
   geometria assada: árvore ≤3,0 m < 4,6 m; pinheiro ≤3,34 m <
   3,9 m na maior escala; boneco esfera 1,25 m). Logo, no caminho
   atual o ADC é rede de segurança, não o clipping principal.
2. **Ordem de desenho**: dentro do material, slots CPU desenham
   antes dos lotes VU1, embora a emissão seja perto→longe. Com Z
   GEQUAL, empate de profundidade resolve pelo último desenhado,
   então superfícies coplanares podem trocar de vencedor ao ligar
   o VU. A CPU desenha tudo na ordem de emissão.
3. **Alpha sem fog no VU1**: loop alpha (flags.w=2) escrevia cor
   crua; CPU aplica fog também em alpha<128. Corrigido por perfil:
   alpha/sombra/glow no EE desde `9315036`.
4. **Arredondamento**: CPU trunca cor sombreada e depois a mistura
   de fog; VU1 mantém float e trunca uma vez. Diferença máxima de
   1/255 por canal — impede pixel-idêntico, não explica artefato.
5. Causas antigas já corrigidas e fora da conta: gate
   `frame_count > 60` (transição ~5 s), PATH3 ultrapassando
   XGKICK, guarda sem cz, LOD1 sem tronco, fog 70–145 m,
   coletor VU1 estourando e descartando geometria, floresta
   forçada para CPU pelo strip do jogador.

## Análise dos 10 prints — baseline 0480E (antes do lote 0484)

Sequência determinística `equiv0480_t12..t30`, cena congelada,
sombras ligadas, marcador vermelho=CPU/verde=VU1. Prints em
`mgeps2-provas/vu1-equivalencia/`.

| Print | Fase | Hash curto | Leitura |
|---|---|---|---|
| t12 | boot | `afbb741d` | tela vermelha "GS OK", etapa 1/8; OSD do PCSX2 contamina o topo |
| t14 | boot | `538a591f` | tela ciano "CENA", etapa 5/8; ainda não é gameplay |
| t16 | CPU | `f00af422` | primeira cena; OSD "Dumping draw data" ainda visível |
| t18 | CPU | `3b523f8a` | referência limpa: terreno claro uniforme, sem manchas escuras grandes |
| t20 | CPU | `3b523f8a` | idêntico ao t18 |
| t22 | CPU | `3b523f8a` | idêntico ao t18 |
| t24 | VU1 | `28a95d15` | mesma geometria, mas facetas do terreno/casa/árvores com cor e manchas escuras divergentes |
| t26 | VU1 | `28a95d15` | idêntico ao t24 |
| t28 | VU1 | `28a95d15` | idêntico ao t24 |
| t30 | CPU | `3b523f8a` | retorno exato à referência CPU |

Métricas t18 CPU × t24 VU1, crop x≥16 (fora o marcador):
MAE 19,558; RMSE 31,929; PSNR 18,05 dB; SSIM 0,7741;
MAE por canal R/G/B 22,67/20,12/15,88; bias −7,76/−2,08/+7,09;
pixels divergentes >8 = 66,23%, >32 = 36,15%; bbox tela inteira;
maior MAE regional no canto inferior esquerdo (38,95). CPU×CPU
(t18×t30) é zero em tudo. Conclusão: captura determinística
provada e divergência CPU×VU1 grande e estrutural, não ruído.
Geometria/posição batem; o defeito dominante é cor/iluminação e
estado de passe, compatível com os defeitos achados na auditoria:
caps sobrescrevendo o fill `VF15` no microprograma e ordenação
PATH1×PATH3 sem MSKPATH3. Correções do lote 0484 foram aplicadas
no código e nos testes host, mas ainda precisam de nova captura
de 10 prints para serem declaradas provadas.

## Piso de ruído das capturas existentes

Mesma build/cena parada, prints t14×t24 (método antigo, relógio de
parede): MAE 0,13–0,26, SSIM ≥0,996, pixels divergentes (>8)
0,8–1,7%. Paridade convincente precisa ficar dentro de ~2× esse
piso, com diff sem estrutura de geometria. Ferramenta:
`tools/vu1_image_compare.py` (MAE/RMSE/PSNR/SSIM/canais/regiões/
bbox/diff amplificado).

## Registro de alterações

| Data | Commit/build | Defeito | Causa | Correção | Evidência | Regressões |
|---|---|---|---|---|---|---|
| 2026-12-31 | `9315036` (GitHub) | alpha/sombra divergentes e sombras caras | loop alpha VU1 sem fog + ADC kill | alpha/sombra/glow no EE; sombras OFF por padrão; alvo 60 Hz | diff auditado; contrato `test_vu1_shader_contract.py` verde | nenhuma conhecida; FPS no alvo não medido |

## Pendências honestas

- Nova sequência de 10 prints após o lote 0484, com as mesmas
  métricas, para provar ou refutar a correção (protocolo em
  `docs/VU1_TEST_MATRIX.md`).
- GS dump real: nunca capturado (hotkey Shift+F8 sem injeção de
  tecla na VM). Não inventar dump.
- FPS/60 Hz: não provado em PCSX2 local (llvmpipe) nem no aparelho
  do Maicon/PS2 real nesta rodada.
- Consulta ChatGPT: o commit `9315036` é a revisão do segundo
  engenheiro integrada após auditoria do diff. Pacote técnico para
  nova rodada de auditoria externa fica em
  `mgeps2-provas/vu1-equivalencia/PERGUNTA-GPT.md` quando gerado;
  envio pela web depende da frente de browser do agente principal.

## Lote 0484 — validação (2026-12-31, missão crítica)

Sequência de 10 prints `equiv0484_t8..t26` (ISO EQUIV sha256
`605575c4...`): boot t8/t10, CPU t12-t20 hash `3b523f8a`
(idêntico à referência 0480E), e na transição para VU1 (t22+)
o jogo **saiu para o browser do PS2** — lote 0484 refutado
como estava. Causa comprovada por leitura do packet2: pacote
VIF usa TTE (tag avança 8 B, cada VIF code 4 B, CNT fecha com
exatamente 2 codes). O 0484 pôs FLUSH+MSKPATH3+NOP+NOP no
`vu1_flush` e MSKPATH3+NOP+FLUSHA+NOP no 1º lote do material:
24 B, `packet2_chain_close_tag` desalinhado, assert aborta
para o browser (comportamento já documentado no código).

Correção 0484b (hipótese única, teste específico): remover os
NOPs excedentes nos dois pontos (NOP só quando `sent != 0`),
regressão travada em `tests/test_vu1_shader_contract.py`
(alinhamento TTE). Nova captura `equiv0484b_*` (ISO EQUIV
sha256 `50b891fd...`): boot t8/t10, CPU t14-t18 `3b523f8a`,
VU1 t20-t22 `effec632` repetido, retorno CPU t24-t32 exato,
VU1 t34-t38 mesmo hash, CPU t40+ exato. Estabilidade e
determinismo provados; sem triângulo gigante, sumiço ou
deformação; geometria idêntica à CPU.

Métricas CPU t14 × VU1 t20 (crop x≥16): MAE 24,282;
RMSE 35,018; PSNR 17,24 dB; SSIM 0,8315; MAE R/G/B
29,98/25,43/17,44; bias −26,80/−20,68/−0,55; divergentes
>8 = 68,62%, >32 = 56,78%; CPU×CPU zero. Ou seja: SSIM
melhorou (0,7741→0,8315) mas MAE piorou (19,558→24,282):
a VU1 ficou sistematicamente mais escura em R/G (terreno
olive vs verde claro), B praticamente igual, céu idêntico.
Amostras de pixel VU/CPU ≈ 0,5–0,75, compatível com termo
difuso Gouraud perdido/reduzido no VU1 (cálculo: normal p/
cima sem difusa dá razões 0,55/0,64/0,74). Equivalência
NÃO alcançada; próximo defeito a atacar é a iluminação.

Regra de prints (Maicon, 2026-12-31): print antigo sempre
apaga ao partir para outra build/rodada (lixeira
recuperável), mantendo só a referência vigente até ser
substituída; assets e vídeos fora da limpeza. Transição
0484→0484b: prints `equiv0484_*` (browser/crash) e ISO
0484E serão removidos após o registro; referência vigente
passa a ser 0484b + baseline 0480E para comparação.

## Experimento decisivo A/B/C/D + causa raiz (2026-12-31)

Consulta GPT realizada de verdade (login do Maicon; conversa
registrada em docs/VU1_GPT_RESPONSE_20261231.md). Acatado:
experimento A CPU / B difuso=0 / C difuso forçado 0,5 / D normal,
liveness por registrador, manter alpha/sombra/glow no EE, meta
MAE<3/SSIM>0,98. Rejeitado/adiado com evidência: latência ACC
como causa (experimentos E/F com NOPs na cadeia = hash idêntico),
estado GS/ALPHA como causa primária (frente GS: sem janela de
vazamento; grade simulada não corrigiu), VF17 caps (ordem provada
pela captura estável).

Resultados (cena congelada, crop x>=16):
- B difuso=0: MAE 28,42, bias -33,3/-25,9/-2,8.
- C difuso=0,5: MAE 15,00, bias -0,98/-0,66/+7,31 (composição ok).
- D normal 0484b: MAE 24,28, bias -26,8/-20,7/-0,55.
- I dot forçado 0,6: MAE 15,77, bias R/G ~0 (wrap ok).
- L normal visualizada: ny=1 no terreno (entrada ok).
- N difuso visualizado: ~0 no terreno. O dot visualizado: negativo.

Causa raiz comprovada: `mulax/madday/maddz.x ACC,VF18,VF09x/y/z`
NÃO é produto escalar. Broadcast: ACC.x acumula
nx*sx + nx*sy + nx*sz = nx*(sx+sy+sz). Terreno nx~0 => dot~0,
difuso~0, VU1 escura. Mesmo idioma errado no fog:
dist2 virava dx*(dx+dy+dz). Correção 0488 nos loops mundo e
modelo: mulx/muly/mulz por componente + addy/addz (dot e dist2),
regressão em tests/test_vu1_shader_contract.py.

## Build 0488 — marco medido

Sequência equiv0488 (ISO EQUIV sha256 3938b6ef...): boot t8/t10,
CPU t14/t16 hash 3b523f8a, VU1 t18-t22 hash 3c843520 repetido,
retorno CPU t24-t32 exato, VU1 t34-t36 mesmo hash, CPU exato.
CPU t14 x VU1 t18: MAE 7,299, RMSE 20,402, PSNR 21,94 dB,
SSIM 0,9252, bias -4,02/-2,06/+8,44, divergentes >8 17,72%,
>32 14,44%. Baseline 0480E: MAE 19,558/SSIM 0,7741; 0484b:
MAE 24,282/SSIM 0,8315. Amostras de pixel terreno/casa/telhado/
árvore/rocha/água/céu praticamente idênticas CPU=VU1.
Sem sombras (experimento): MAE 4,004, SSIM 0,9846, bias
-0,96/+2,32/+5,73 — divergência restante concentrada em
sombras (cinza DATE/penumbra aparece no VU1, quase não na CPU)
e cantos inferiores perto da câmera (ordem coplanar/clipping
de borda). Equivalência total ainda NÃO declarada; meta
MAE<3 com sombras ligadas segue aberta.
ISO normal (EQUIV=0) MGES_001.00.MGEPS2_0488.iso sha256
d9d171ac..., make test verde, contrato VU1 verde.
FPS/PS2 real: não provados nesta rodada local.

Evidência do aparelho do Maicon (PCSX2 celular, build de
experimento ultima-1139, NÃO PS2 real): VU1 verde saturado em
branco a 29,98 FPS (EE 62%, VU 14,7%) vs CPU vermelho cores
corretas a 19,99 FPS (EE 66,7%, VU 0%). Registrado como
validação no aparelho dele de que VU1 é mais rápida (~30 vs
~20) e de que variante de experimento saturada não pode ser
build de marco — a 0488 não contém difuso forçado/amplificado.

Prints: transição 0484b/experimentos -> 0488 apaga prints
equiv0484_*, expB..expS e diffs antigos (lixeira recuperável),
mantendo baseline 0480E + sequência 0488 vigente.
