# VU1 Test Matrix — equivalência CPU × VU1

Cada caso precisa de resultado comparável CPU e VU1 na mesma cena,
câmera, iluminação e configuração. Métricas obrigatórias por par:
MAE, RMSE, PSNR, SSIM, diferença por canal, pixels divergentes,
bounding box dos artefatos e diff amplificado
(`tools/vu1_image_compare.py`).

## Protocolo de captura determinística

1. Build de captura com `MGE_EQUIV_CAPTURE=1` (compile-time, fora da
   build normal): cena congelada (dt=0, elapsed fixo, qualidade
   fixa, sombras ligadas para exercitar alpha CPU) e VU alternando
   por contagem de frames — CPU, VU1, CPU na mesma run.
2. PCSX2 local com datapath limpo, renderer declarado, prints
   validados (640×448, não-pretos) e sha256 da ISO/PNGs no
   relatório. Print local não prova FPS nem PS2 real.
3. Aceite: MAE(CPU,VU) ≤ ~2× MAE(CPU1,CPU2) da própria run,
   SSIM ≥0,99, pixels >32 abaixo de ~0,2% e diff sem silhueta de
   geometria. Repetir em movimento quando houver injeção de input.

## Análise obrigatória de prints — sempre assim

Ordem permanente do Maicon (2026-12-31): **sempre analisar prints
assim**, nunca por um print isolado nem só "olhando se ficou bom".

1. **Sequência de 10 prints** quando houver captura em série:
   boot/transição, CPU, VU1, retorno CPU e repetições da mesma fase.
   Identificar cada print por arquivo, fase/marcador, tamanho,
   hash e média RGB. Hash repetido prova determinismo/estabilidade
   da fase, não são cenas distintas.
2. **Validade da captura**: descartar print preto, janela fora do
   crop, OSD/notificação do emulador e geometria de captura
   diferente. Declarar contaminação quando existir.
3. **Inspeção visual de cada frame distinto**: sumiço de geometria,
   triângulo gigante/spike, clipping nas bordas, árvores/fundo,
   terreno/água, casa/poço/barris/props, boneco, céu/nuvens,
   fog, Gouraud/cor, alpha, sombra/DATE, ordem/coplanar e textura.
4. **Métricas CPU×VU e piso CPU×CPU** na mesma cena/câmera/tempo/
   qualidade, recortando marcador/OSD: MAE, RMSE, PSNR, SSIM,
   MAE/bias por canal, pixels divergentes >8 e >32, bounding box,
   MAE por região 3×3, diferença máxima e diff amplificado.
5. **Conclusão com causa**: separar fato visual, métrica, hipótese
   de código e o que ainda falta provar. Print PCSX2 local não
   prova FPS, ARMSX2 nem PS2 real.
6. **Registro**: tabela print a print + JSON/diff/relatório salvos
   na pasta de provas da rodada.

## Matriz

| # | Caso | Como exercitar | Estado |
|---|---|---|---|
| 1 | Triângulo dentro do frustum | cena parada spawn | pendente par CPU/VU |
| 2 | Cruzando near plane | câmera encostada em tronco/parede | pendente |
| 3 | Cruzando far plane | montanha/fundo no horizonte | pendente |
| 4 | Borda da tela | árvore cortada na lateral | pendente |
| 5 | Fora do guard band | geometria perto da câmera | pendente |
| 6 | Strip com restart ADC | boneco (strip VU1) parado/andando | pendente |
| 7 | W muito pequeno | objeto a <0,35 m da câmera | pendente |
| 8 | Geometria distante | pinheiros do fundo com fog | pendente |
| 9 | Gouraud | copas/troncos com normal flat | pendente |
| 10 | Fog 15–70 m | fundo da floresta | contrato host verde |
| 11 | Alpha | penumbra/glow (CPU desde 9315036) | contrato host verde |
| 12 | Sombra DATE | contato árvore/casa/poço, sombras ON | pendente visual |
| 13 | Sobreposição de superfícies | lago×chão, sombra×receptor | pendente |
| 14 | Z-fighting/coplanar | empate de profundidade CPU×VU ordem | hipótese aberta |
| 15 | Objetos próximos e distantes | mesma cena spawn | pendente |
| 16 | Terreno | chão com relevo da floresta | pendente |
| 17 | Casa/poço/barris | estático em células | pendente |
| 18 | Vegetação | instâncias LOD0/LOD1 com tronco | pendente |
| 19 | Personagem | boneco strip/modelo VU1 × lista CPU | pendente |
| 20 | Movimento | andar/girar câmera (input injetado ou alvo) | bloqueado local |

## Regressões host existentes

- `tests/test_vu1_shader_contract.py`: fog CPU/VU1 15–70 m, alpha
  opaco 128, caps Gouraud, AO alpha=128, clipping preservando
  normal, overflow caindo para CPU, perfil estável 9315036.
- `tests/test_vu1_ref.c`: modelo numérico VU1 × projeção CPU.
- `tests/test_clip_cmdlist.c`: clipping geométrico e atributos.
- `tests/test_batch_capacity.c`: reserva atômica/overflow DMA REF.
