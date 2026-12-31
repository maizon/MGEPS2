# Resposta do ChatGPT (segundo engenheiro) — 2026-12-31

Conversa: https://chatgpt.com/c/6b36655c-9344-83ae-861c-b1f6672e395f
Pacote enviado: docs/VU1_GPT_AUDIT_PACKAGE.md (login feito pelo Maicon
pessoalmente; nenhuma credencial inserida pelo agente).

## Parecer executivo do GPT
- Hipótese de perda/redução do termo difuso: plausível, prioridade máxima,
  mas não demonstrado que o defeito seja só FMAC/ACC.
- Equivalência geométrica + céu idêntico => transformação e parte do
  pipeline de cor/fog ok; escurecimento seletivo R/G aponta iluminação,
  representação intermediária ou interpretação dos dados ao GS.
- Caps corrigidas escurecerem mais = defeito antigo mascarava divergência.
- Ordem de investigação: (1) cadeia do difuso e dependências ACC;
  (2) sobrescrita VF24/VF14/VF25/VF17; (3) precisão/escala/saturação;
  (4) correspondência registradores CPU×VU1; (5) estado GS efetivo;
  (6) truncamento/quantização. Não mexer fog/clipping/geometria antes de 1–4.
- Ressalva: sem os arquivos-fonte integrais, audita hardware/condições de
  falha, não aponta instrução específica.

## Respostas às 8 dúvidas (síntese fiel)
1. **Latências/ACC (crítica):** FMAC pipeline 6 estágios, throughput 1/ciclo;
   RAW em VF tem interlock automático (até 3 ciclos, por componente);
   **ACC NÃO tem verificação automática de dependência** — gap de 4 ciclos
   pode bastar p/ VF, mas não garante cadeia ACC (mulax/maddw/mulay).
   Investigar valor de ACC lido por cada instrução; evitar acumulações
   sucessivas sem etapa independente; materializar intermediários.
2. **Sobrescrita VF24/VF14/VF25/MR32 (crítica):** risco real. MR32 permuta
   (x,y,z,w)->(w,x,y,z), muda significado. Fazer liveness por registrador e
   por loop (mundo/modelo/alpha/pacote GIF). Teste decisivo: salvar VF24.x
   em scratch logo após calcular o difuso e comparar antes da composição.
   NOP não corrige sobrescrita.
3. **VF17 caps×posição (alta):** reutilização não é segura sem provar ordem
   das últimas leituras. Sequência segura: caps -> aplicar ao RGB ->
   finalizar cor -> carregar posição -> pacote. Recomenda registrador
   dedicado p/ caps. add.w só mexe W; conferir máscara do muli literalmente.
4. **Clipping/ADC/FCAND (alta):** CLIP+FCAND legítimo; FCAND testa histórico
   de clipping (24 bits), não frustum direto. Fatores 0,6/0,45/0,9 não
   validados sem a transformação precedente (mudam o volume). +6 ciclos não
   é requisito universal; conferir posição dos CLIPs, máscara, branch e
   delay slot. ADC != flags de clipping nem substitui rejeição geométrica.
5. **PATH1×PATH3/MSKPATH3/FLUSH (crítica sync):** prioridade PATH1>PATH2>
   PATH3, um caminho por vez, prioridade ao fim do pacote ativo.
   MSKPATH3 segura PATH3 na FIFO (16 qwords), **não bloqueia PATH1** nem é
   trava geral. Estratégia atual plausível, não prova ordem do próximo
   material. FLUSH != FLUSHA (escopos distintos); nenhum garante restauração
   de estado GS (estado é global, não isolado por PATH). Registrar GIF_STAT,
   caminho ativo, filas, FIFO, máscara, fim de DMA, EOP.
6. **GS (alta, secundária):** GS não tem iluminação por origem de pacote.
   COLCLAMP indireto; PABE depende alpha; FBA/TEXA/TEST improváveis como
   causa primária; **ALPHA é o candidato principal** entre os estados.
   Teste obrigatório: ABE/PABE desligados, TEST/COLCLAMP/FBA idênticos,
   mesmo RGBAQ/alpha e framebuffer inicial; se bias R/G persistir, hipótese
   blending perde força.
7. **Fog/alpha (manter arquitetura):** manter alpha/sombra/glow no EE; não
   reintroduzir fog no VU1 antes de corrigir iluminação. Céu idêntico
   enfraquece defeito global de fog. Tabela: geometria/Gouraud/caps/AO VU1,
   fog VU1 após validação, alpha/sombra/glow EE.
8. **Arredondamento (média):** teto 1/255 não demonstrado; MAE 24,3 e bias
   -26,8/-20,7 são grandes demais p/ quantização — compatível com
   contribuição de iluminação/escala/composição. Separar precisão FMAC,
   acumulação, FTOI0, saturação/wrap, escala antes da conversão.

## Auditoria matemática / experimento decisivo
Razões sem-difuso/completa 0,554/0,635/0,737 = indício forte, não prova
(RGB final depende de cor base, tint, caps, AO, fog, clamp, framebuffer).
Hipóteses: A) ACC não entrega o esperado; B) VF24 sobrescrito/rotacionado;
C) escala/coeficiente do difuso diverge.
Experimento em 4 versões determinísticas: A CPU original; B VU1 difuso=0;
C VU1 difuso forçado constante (ex. 0,5); D VU1 difuso normal.
C ok + D falha => falha antes/durante geração do difuso.
C também falha => composição/caps/AO/conversão.

## Plano e aceite propostos pelo GPT
12 frentes (dependências FMAC, ACC, liveness, VF17, matemática, escala,
CLIP/FCAND/ADC, GIF PATH, FLUSH, estado GS, fog/alpha, regressão) sem
misturar clipping+iluminação+sync no mesmo commit experimental.
Meta inicial sugerida: MAE < 3, SSIM > 0,98, bias RGB ~0, sem regiões
extensas >8, determinismo, CPU×CPU zero, sem crash.
Contestação principal: 4 ciclos não resolvem todas as dependências FMAC;
ACC é a exceção fundamental. Concordância principal: perda do difuso é
quantitativamente plausível.
Pedido dele p/ revisão conclusiva: vu1_transform.vsm e main.c completos,
headers qwords 11–15/21, vu1_flush e vu1_draw_batch completos, log 0484b,
GS dump em texto, capturas CPU/VU1 da cena congelada.
