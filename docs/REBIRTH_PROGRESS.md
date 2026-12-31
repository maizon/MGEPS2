# REBIRTH Progress — MGEPS2 (retomada)

- 2026-12-31: causa raiz difuso/fog (broadcast ACC) corrigida
  na 0488. MAE 24,28 (0484b) -> 7,30 com sombras, 4,00 sem;
  SSIM 0,9252/0,9846. ISO 0488 sha256 d9d171ac (normal),
  EQUIV 3938b6ef. make test + contrato verdes.
- Aberto: sombras DATE/penumbra divergentes, cantos inferiores
  coplanar/clipping, push main do lote positivo, pacote de
  fontes p/ GPT (pronto p/ envio), FPS/PS2 real do Maicon.
- Próximo: equivalência de sombras sem alterar CPU p/ mascarar;
  depois MAE<3 com sombras ligadas.
- 2026-12-31 11:48: Maicon ordenou REBIRTH TOTAL (refazer
  todo o sistema gráfico do zero). Lote 0488 pushado na main
  (d9eb0f0) como referência legacy congelada. Frentes em
  paralelo: A interfaces/sombra, B novo microprograma VU1,
  C laboratório visual (entregue: captura reproduzível,
  matriz 22 cenas, critérios MAE<1 sintéticas / MAE<3
  integração com sombras), D arqueologia b11c23a x 24de809 x
  atual, E compilar/rodar b11c23a como está. Núcleo host
  rebirth.c + test_rebirth verdes.
- Feedback Maicon 11:54: verde (VU1) continua bugado no
  MUNDO ABERTO, nao no carrinho/cena congelada. Equivalencia
  0488 da cena congelada NAO representa o mundo aberto.
  Validacao obrigatoria REBIRTH: mundo aberto real (mapa/
  predios/vegetacao/personagem em movimento, sequencia de 10
  prints CPUxVU1). Nenhum marco sem equivalencia tambem la.
- RB1/RB2 contrato alpha-FB (ceu 127): imagem identica a 0488
  nas duas fases (MAE CPUxVU segue 7,299) — hipotese DATE
  sobre ceu refutada na cena congelada; contrato mantido por
  construcao, residuo e Z coplanar/penumbra/ordem.
- Lab mundo aberto EQUIV=2 (12 cenas, 30 CPU+30 VU mesma
  posicao): MAE CPUxVU 3,1-9,8 conforme cena; blobs escuros
  de sombra so na fase VU1, CPU quase sem sombra (labow_t20
  x t22). Sem sombras (NOSHADOW): cenas pareadas MAE 0,06
  SSIM 0,9999 — geometria/luz VU1 equivalentes; a divergencia
  do mundo aberto e o sistema de sombra, nao transform/luz.
- Hipoteses refutadas com print salvo: DATE desligado no
  nucleo (MAE identico), bias +0,39 m (sombra CPU continua
  invisivel). Proximo: DATE tambem na penumbra (anti-
  empilhamento completo) sob REBIRTH.
- Metodo Maicon 11:58: print com defeito salvo como
  evidencia, comparar em lote, nao parar construcao p/ print.
- REGRA Maicon 12:08: sombras e efeitos nao essenciais
  DESLIGADOS, foco total compatibilidade CPUxVU1 mundo
  aberto; beleza/suavidade/desempenho depois, efeitos
  voltam um por um provados. Nao e esconder defeito: e
  isolar a base. cfg_effects/cfg_shadows=0 no REBIRTH
  (jogo e lab EQUIV).
- Flush wait REBIRTH (MSKPATH3) sem efeito no PCSX2
  (MAE identico): mantido por correcao de ordenacao,
  nao como correcao da sombra.
- COMPAT (sombras/efeitos off) lab mundo aberto: cenas
  pareadas MAE 0,013-0,068 SSIM 0,9999-1,0 bias ~0
  (rbcompat t22/t26, t38/t40, t42/t74, t46/t80, t54/t58).
  Cenas MAE 2,7-3,4 sao invalidas: banner OSD GS dump
  (t12) e camera submersa no lago (t32/t34, caminho do lab
  cruza a agua). Base geometria/luz/fog CPUxVU1 equivalente
  no mundo aberto sem efeitos. Prints com defeito salvos
  rbcompat_* p/ comparar depois.
- REGRA build lab x jogavel (Maicon 12:11-12:12): ele
  testou a RBCOMPAT de LABORATORIO (EQUIV=2): dt=0, boneco
  teleportado por cena, marcador CPU/VU, sem controle —
  "boneco nem anda", audio de fundo bugado. Confirmado no
  codigo: lab congela simulacao p/ print deterministico.
  NUNCA entregar build de print como teste jogavel sem
  avisar. Jogavel separada: MGES_001.00.MGEPS2_RBJOG.iso
  (EQUIV=0, REBIRTH=1, sombras/efeitos off, controle e
  audio normais), prints rbnormal_* sem marcador, nuvens
  andando (elapsed real). Lab fica em vu1-equivalencia/.
- LABCAR EQUIV=3 (12 angulos carro): MAE 2,4-14,7. Blobs
  bege = glow farol + piscina de luz incondicionais (efeito
  nao gated): gated por cfg_effects, pior MAE 14,7->7,4.
  Residuo: envmap do carro saturado/quadrados so VU1
  (pixel carro CPU 168,43,32 x VU 255,85,46; chao/agua
  iguais). Estado textura GS identico nos dois caminhos
  (mesmo pacote sec3: TEX env, LOD max0 linear, STQ
  perspectiva nos dois; prim TME/FST=0 iguais) — divergencia
  esta no caminho VU do env (STQ/UV), nao no registrador.
  Compat: b_env CPU no REBIRTH => LABCAR MAE 0,068-0,119
  SSIM 0,9999 todos angulos. Env volta ao VU1 quando o
  STQ equivaler provado (fase beleza: textura VU mais
  realista vira padrao se sa).
- Microprograma rebirth_vu1.vsm: guarda clip exata
  (mulw.w, sem +1 do VF00.w) e alpha RGBAQ 128 exato;
  lab mundo aberto MAE inalterado 0,013-0,068.
- ELF jogavel direto (sem ISO), nome unico serie_data-hora_
  hash6: MGEPS2_RBJOG_20261231-1225_5a8737.elf.
- MARCO validado no aparelho do Maicon 12:27:
  MGEPS2_RBJOG_20261231-1225_5a8737.elf — "Testei e bugs
  sumiram quase todos". Defeitos angulo do carro/modelos/
  chao praticamente resolvidos na jogavel pos-LABCAR.
  Resíduo: aguardando ele dizer o que restou (um por vez).
  Proximo: equilibrar EE 50-60% x VU 10% (medido por ele),
  so depois efeitos um por um provados.
- REBIRTH unico sistema grafico (Maicon 12:28: antiga pode
  deletar): toggles MGE_REBIRTH removidos, vu1_transform.vsm
  legacy p/ lixeira recuperavel (expira 2027-01-30),
  historico no Git (b11c23a/0488 recuperaveis). Env VU +
  NOP latencia STQ testado e refutado (MAE labcar segue
  2,8-4,3): env continua CPU.
