# Pacote de auditoria externa (ChatGPT) — VU1 MGEPS2

Segundo engenheiro de renderização. Pedido: auditoria independente
das hipóteses abaixo contra o código real (não aceitar sem conferir).
Sem BIOS, sem segredos, sem assets comerciais neste pacote.

## Contexto

- Engine própria PS2 (C/PS2SDK, EE+VU1 assembly dvp-as, GIF/XGKICK).
- CPU é a referência visual; VU1 deve reproduzir a mesma imagem.
- Cena de teste congelada (EQUIV=1): mesma câmera/iluminação,
  VU alterna por frames, marcador vermelho=CPU, verde=VU1.
- Arquivos: `src/platform/ps2/main.c` (EE: shade_rgb ~L1588,
  batch_vertex ~L1625, batch_triangle ~L1753, vu1_init_consts
  ~L5099, vu1_draw_batch ~L5140, vu1_flush ~L5060),
  `src/platform/ps2/vu1_transform.vsm` (microprograma inteiro,
  loop mundo ~L82-200, modelo e alpha depois).

## Evidência medida (PCSX2 local, cena congelada)

- Baseline 0480E: CPU×VU MAE 19,558, RMSE 31,929, PSNR 18,05 dB,
  SSIM 0,7741, bias R/G/B −7,76/−2,08/+7,09, CPU×CPU zero.
- Lote 0484 (caps de cor VF15→VF17 no vsm; MSKPATH3 no 1º lote
  do material e FLUSH+MSKPATH3(0) no vu1_flush; far-band e
  skip-guard): jogo saía para o browser do PS2 na fase VU1.
  Causa comprovada: alinhamento TTE do packet2 (tag 8 B + codes
  de 4 B; CNT fecha com 2 codes) — NOPs a mais desalinhavam o
  close_tag e o assert abortava. Corrigido em 0484b removendo
  NOPs excedentes; regressão no teste de contrato host.
- 0484b: VU1 estável e determinística, geometria idêntica à CPU,
  retorno CPU exato. Métricas CPU×VU: MAE 24,282, RMSE 35,018,
  PSNR 17,24 dB, SSIM 0,8315, bias −26,80/−20,68/−0,55,
  divergentes >8 = 68,62%, >32 = 56,78%. VU1 sistematicamente
  mais escura em R/G (terreno olive vs verde claro), B ~igual,
  céu idêntico. Amostras de pixel VU/CPU ≈ 0,5–0,75.
- Cálculo de referência (normal p/ cima, sol 0.65/0.60/0.47):
  luz CPU lr/lg/lb ≈ 0,921/0,801/0,775. Sem o termo difuso:
  0,510/0,509/0,571 → razões 0,55/0,64/0,74, próximas das
  amostras. Hipótese principal: termo difuso Gouraud perdido ou
  reduzido no caminho VU1.

## Fórmula (conferida termo a termo)

CPU shade_rgb: dot=n·sol; wrap=clamp((dot+0.38)*0.7246);
diff=wrap²; fill=max(0,−0.62nx+0.30ny−0.52nz);
hemi=0.5+0.42ny; l=base(0.28,0.31,0.34)+hemi*(0.20,0.20,0.22)
+diff*(0.74,0.58,0.44)+fill*(0,0.05,0.26); tint (1.10,1,0.92);
caps (1.22,1.15,1.12); cor*AO; clamp 255; fog smoothstep
15–70 m depois, truncando por etapa.
VU1: mesmos coeficientes no header qwords 11–15 e caps q21;
VF25=(fill,hemi), VF24.x=diff, VF23 acumula via ACC
(mulay/maddw/mulax), tint VF16, mini caps VF17, mulw AO
(VF30=|code|), RGBAQ w=128, fog VF27.x smoothstep, ftoi0.

## Dúvidas técnicas para auditoria independente

1. Latências FMAC/ACC/load no VU1 micro mode: os gaps de
   4 ciclos entre produtor e consumidor no vsm bastam, ou algum
   uso lê valor velho (em especial cadeia do diff VF24 e ACC
   entre mulax/maddw consecutivos)? Há interlock de hardware
   para VF/ACC ou é tudo manual?
2. O termo difuso pode estar sendo zerado por sobrescrita de
   registrador (VF24/VF14/VF25) entre loops mundo/modelo/alpha
   ou pelo mr32 do início do loop?
3. mini.xyz com caps em VF17: VF17 também é posição (lq 21
   sobrescreve depois do transform) — algum uso posterior da
   posição quebra? E o add.w VF17 (guarda) antes dos muli?
4. Clipping/ADC: clipw com guarda escalada x*0,6/y*0,45/z*0,9
   + fcand 0x3FFFF a +6 ciclos está correto p/ matar o
   triângulo sem spike? EE roteia cruzando near/far p/ CPU.
5. Ordem PATH1×PATH3: MSKPATH3(1) no 1º lote + FLUSH+
   MSKPATH3(0) no flush é suficiente p/ estado do próximo
   material não alcançar a cauda XGKICK? FLUSH vs FLUSHA:
   quem espera o GIF drenar de verdade?
6. GS: algum estado (COLCLAMP, PABE, FBA, TEXA, ALPHA, TEST)
   pode escurecer seletivamente R/G no caminho XGKICK vs
   PATH3 da CPU, com B intacto?
7. Fog/Gouraud/alpha: alpha/sombra/glow estão no EE desde
   9315036 (loop alpha VU1 sem fog). Manter assim ou há ganho
   real em voltar ao VU1 com fog?
8. Arredondamento: CPU trunca 2x, VU1 1x — teto de 1/255.
   Alguma outra fonte de divergência sistemática maior?

## O que já foi descartado

- Matemática divergente (constantes iguais nos dois lados).
- Geometria/clipping nesta cena (silhuetas idênticas).
- Ruído de captura (CPU×CPU zero, hashes repetidos).
- Caps sobrescrevendo fill VF15 (corrigido, escureceu mais:
  ou seja, o bug antigo mascarava parte do escurecimento).

## Registro da consulta

- Pacote montado em 2026-12-31 pela frente VU1.
- Tentativa concreta 2026-12-31 ~11:20 BRT: frente de browser
  do agente principal abriu chatgpt.com nos dois navegadores
  disponíveis; nenhum tinha sessão logada (botões Entrar/
  Cadastre-se, sem conta). Login novo é proibido sem o Maicon,
  então nenhuma mensagem foi enviada e nenhuma consulta é
  declarada. Bloqueio externo real: depende de sessão logada
  do Maicon. Pacote pronto para envio imediato quando houver
  sessão; correções de baixo risco fundamentadas seguem sem
  travar, mudanças estruturais de alto risco aguardam segunda
  análise ou evidência equivalente forte.
