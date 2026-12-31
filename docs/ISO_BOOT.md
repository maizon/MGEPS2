# ISO de boot da MGEPS2 — como gerar e como testar

> **Estado honesto: boot provado, cena ainda NÃO visível.**
> A ISO gerada por `tools/make_iso.py` deu boot no ARMSX2 do
> Maicon (log real de 2026-12-30 abaixo): o ELF executa a
> ~59 fps, mas a tela ficou preta — problema de apresentação,
> não de boot nem de trava. Correção diagnóstica em andamento
> (640×448, etapas coloridas de tela cheia); causa só se declara
> com a próxima foto/log dele.

## Gerar a ISO

Só Python 3 com biblioteca padrão, sem instalar nada:

```sh
# NTSC (padrao): compila, empacota a cidade e monta a ISO completa.
make -f Makefile.ps2 iso

# PAL:
make -f Makefile.ps2 iso VMODE=PAL
```

O alvo `iso` inclui automaticamente `AUDSRV.IRX`, `CHUNK0.MGC`
e `CITY.BIN`; nao e mais necessario montar os extras manualmente.

- **CITY.BIN é obrigatório para o streaming da cidade.** O runtime
  abre `cdrom0:\\CITY.BIN;1` e lê os 64 blocos de 4096 bytes
  empacotados por `tools/pack_city.py`. O alvo `make -f Makefile.ps2 iso` inclui-o automaticamente. Sem esse extra a ISO ainda
  boota, mas a cidade transmitida do disco nunca fica disponível.
- O arquivo de entrada precisa ser um ELF de verdade (a ferramenta
  confere o magic `\x7fELF` e recusa qualquer outra coisa com erro
  claro, sem gerar ISO).
- Dentro da ISO o executável é renomeado para `MGES_001.00;1` e um
  `SYSTEM.CNF;1` é gerado apontando para ele:

  ```
  BOOT2 = cdrom0:\MGES_001.00;1
  VER = 1.00
  VMODE = NTSC
  ```

- A geração é **determinística**: as datas gravadas na ISO são uma
  data fixa documentada no código (`2026-12-30`), nunca o relógio.
  Mesmo ELF + mesmo `--vmode` = mesmos bytes, sempre.
- Estrutura gerada (setores de 2048 bytes): área de sistema zerada,
  Primary Volume Descriptor no setor 16 (volume `MGEPS2`), terminador
  no 17, path tables L/M nos 18/19, diretório raiz no 20,
  `SYSTEM.CNF` no 21 e o executável a partir do 22.
- Conferência automática da estrutura (parseia a ISO por conta
  própria, sem reusar o gerador):

  ```sh
  python3 tests/test_make_iso.py
  ```

Exemplo real já gerado nesta máquina a partir do ELF atual
(`build/mgeps2.elf`, 2.061.584 bytes): ISO de **2.107.392 bytes**
(1029 setores), reconhecida pelo comando `file` como
`ISO 9660 CD-ROM filesystem data 'MGEPS2'`. Isso prova a estrutura da
imagem — **não** prova que ela boota.

## Por que aparece "Please insert a PlayStation or PlayStation 2 format disc"

Essa tela é do **BIOS do PS2**, não do nosso código. Ela aparece no
**Full Boot**: o emulador roda a sequência de boot completa do BIOS,
que verifica a **autenticação do disco** (se é um disco original
licenciado). Um disco/ISO homebrew não tem essa autenticação, então o
BIOS recusa e mostra essa tela — mesmo que a ISO esteja perfeita e o
ELF esteja bom. Ou seja: cair nessa tela **não** significa que a
engine quebrou; significa que o boot parou antes de carregar qualquer
código nosso.

O **Fast Boot** pula a sequência do BIOS: o emulador lê o
`SYSTEM.CNF` do disco, pega a linha `BOOT2` e carrega o ELF indicado
direto. É o modo certo para homebrew no PCSX2/ARMSX2. Sem Fast Boot,
nenhuma ISO homebrew boota — nem a nossa, nem a de ninguém.

(Num PS2 real sem modificação vale o mesmo raciocínio: disco homebrew
não boota direto; o caminho é um loader como o OPL, ver abaixo.)

## Passo a passo no ARMSX2 (Android)

Os nomes exatos de menu variam conforme a versão do app; onde houver
dúvida, está marcado **"procure por"** — não decore caminho de menu
deste documento como se fosse garantido.

1. Copie a ISO gerada (`mgeps2.iso`) para o celular, numa pasta que o
   ARMSX2 enxergue.
2. Abra o ARMSX2 e localize o jogo/ISO na lista. Se não aparecer,
   **procure por** uma opção de adicionar pasta de jogos / atualizar a
   lista e aponte para a pasta onde a ISO está.
3. Abra as **configurações do jogo** (geralmente um ícone de
   engrenagem no item do jogo, ou pressionar e segurar o item —
   **procure por** "configurações do jogo" / "game settings").
4. **Ative o Fast Boot** (**procure por** "Fast Boot" nas
   configurações do jogo ou nas configurações gerais/sistema do app)
   e salve/aplique se o app pedir.
5. Nas configurações gráficas, deixe **Graphics API em Automatic**
   (**procure por** "Graphics API"), para o app escolher a API que
   funciona no aparelho em vez de forçar uma que pode falhar.
6. Feche o jogo por completo se ele já estava aberto (a mudança de
   Fast Boot vale na abertura) e **abra a ISO como disco** — ou seja,
   inicie o jogo pela ISO, não tente abrir o ELF solto.
7. Se abrir a cena do mundo com o overlay (fps/VU1/CHK/AUD), o boot
   funcionou: siga o checklist de prova abaixo. Se voltar a tela do
   BIOS pedindo disco, o Fast Boot provavelmente não ficou ativo para
   esse jogo — confira o passo 4 antes de culpar a ISO.

## OPL como disco normal (decisão do Maicon, 2026-12-30)

**SMB fora do jogo.** O alvo é rodar a ISO pelo OPL como um
disco normal: a engine lê chunks/áudio de `cdrom0:` como um
jogo comercial, sem depender de share de rede virar device
para o ELF. O perfil de mídia padrão do núcleo é DISCO/OPL
(`MGE_MEDIA_DISC`, orçamento conservador de 2,75 MiB/s).

**Regra de todas as builds (2026-12-31, ISO não listava no OPL):**

1. **Nome do arquivo:** `MGES_001.00.<TITULO>.iso`, no máximo
   **32 caracteres** no total (ex.: `MGES_001.00.MGEPS2_0056.iso`).
   Nomes longos de build (`MGEPS2-0056-gpt-tudo-strip-decimado.iso`,
   39 chars) podem não aparecer na lista do OPL. O
   `tools/make_iso.py` avisa nome fora do padrão e
   `--strict-opl` recusa gerar.
2. **Pasta pela mídia/tamanho:** imagem **< 700 MiB vai na pasta
   `CD`** do OPL; **> 700 MiB vai na pasta `DVD`**. Nossa ISO tem
   ~4 MB, ou seja, é mídia **CD** — colocar na pasta `DVD` pode
   não reconhecer. Quem faz questão da pasta `DVD` gera imagem
   DVD de verdade com padding: `make -f Makefile.ps2 iso MEDIA=dvd`
   (arquivo de ~700 MB; o padrão continua CD).
3. Dentro da ISO quem manda é o `SYSTEM.CNF`, apontando
   `BOOT2 = cdrom0:\MGES_001.00;1` (conferido byte a byte nos
   testes). O `make -f Makefile.ps2 iso` já entrega a cópia com
   nome válido em `build/MGES_001.00.MGEPS2.iso`.
4. USB: FAT32, arquivo desfragmentado e dispositivo USB ativado
   nas configurações do OPL (MANUAL ou AUTO), senão a lista nem
   aparece.
5. Inicie a ISO pela lista do OPL.

Também aqui: caminho descrito, **boot ainda não provado** nesse alvo.
Conferência automática das regras: `python3 tests/test_opl_iso.py`.

## Checklist de prova (para o Maicon mandar de volta)

- [ ] **Foto da tela** logo após abrir a ISO (a cena que aparecer,
      seja a do mundo, seja erro — foto do erro também é prova útil).
- [ ] **Overlay legível na foto**: fps, VU1, CHK e AUD visíveis, com
      os valores que estiverem mostrando.
- [ ] **Controles**: direcional/analógico e botões respondem? O que
      cada um fez na tela?
- [ ] **Som**: saiu o tom de áudio de teste?
- [ ] **Estabilidade**: rodou quanto tempo sem travar? Travou em que
      momento?
- [ ] **Contexto**: Fast Boot estava ligado? Graphics API em
      Automatic? Qual a versão do ARMSX2?

Com isso dá para separar as hipóteses: se nem com Fast Boot sair da
tela do BIOS, o problema está na ISO/`SYSTEM.CNF`/configuração; se a
cena abrir, o boot está provado e o próximo gargalo passa a ser
desempenho e comportamento no alvo.

## Tela preta apos o boot (prova real, 2026-12-30)

Sintoma confirmado pelo Maicon no ARMSX2 (Android): a ISO v2
(SYSTEM.CNF com `BOOT2 = cdrom0:\MGES_001.00;1`) **deu boot**,
mas depois ficou **tela preta total**. Ou seja: ISO e boot
resolvidos; o ELF travava ou nao apresentava o primeiro frame.
Causa ainda **nao provada** — os suspeitos, na ordem do boot
antigo, eram: upload de textura (`dma_wait_fast` +
`draw_wait_finish`), `SifLoadModule` do pad sem `SifInitRpc`
previo, upload do microprograma VU1 (`dma_channel_wait` no
VIF1), `fopen` de chunk em `host:`/`mass:` e init do audsrv
(`SifExecModuleBuffer`), todos antes do primeiro frame — qualquer
trava ali era tela preta muda.

O que foi protegido (sem declarar causa):

- `SifInitRpc(0)` antes de qualquer `SifLoadModule`.
- **Estagios visiveis**: antes de cada passo arriscado o ELF
  desenha "MGEPS2 BOOT" + nome da etapa e apresenta de verdade
  (finish + vsync + framebuffer exibido). Se travar, a ultima
  etapa fica na tela.
- Chunk e audio sairam do caminho critico: rodam depois do
  primeiro frame da cena, tambem com estagio visivel antes.
- O cubo so usa o VU1 depois de 60 frames de cena por CPU:
  se a cena aparece e trava ~1 s depois, o suspeito e o VU1.

### Como ler os estagios na tela

| Tela | Significado |
| --- | --- |
| Preta (nada) | Nem o GS apresentou: problema antes do primeiro estagio |
| `GS OK` (etapa 1) | Travou desenhando/apresentando o estagio 2 |
| `TEXTURA` (2) | Travou no upload da textura (DMA GIF/finish) |
| `PAD` (3) | Travou carregando SIO2MAN/PADMAN ou abrindo a porta |
| `VU1` (4) | Travou no upload do microprograma (DMA VIF1) |
| `CENA` (5) | Travou no primeiro frame da cena (pacote GIF do mundo) |
| Cena aparece, depois `CHUNK` (6) | Travou no `fopen` do chunk |
| `AUDIO` (7) | Travou no init do audsrv/SPU2 |
| `PRONTO` (8) e cena volta | Boot completo; overlay mostra VU1/CHK/AUD |
| Cena ok e trava ~1 s depois | Suspeito: primeiro desenho do cubo pelo VU1 |

Se travar, fotografe a tela com a etapa visivel — e a prova que
diz exatamente onde parou.

## Log real do ARMSX2 (2026-12-30 16:26) — nao era trava, era apresentacao

Log do Maicon (Galaxy A07 SM-A075M, Mali-G57, Vulkan malisx2,
mtvu=1, vu1Instant=1), ISO com estagios de boot (ELF 2.151.568
bytes):

- ISO reconhecida: `(SYSTEM.CNF) Detected PS2 Disc =
  cdrom0:\MGES_001.00;1`, Image type CD, 1073 blocks, serial
  MGES-00100, CRC 351C471E.
- `fastboot=0` (Full Boot, BIOS USA v01.60); PS2LOGO falhou
  (esperado em homebrew) e mesmo assim o ELF executou:
  `ELF cdrom0:\MGES_001.00;1 with entry point at 0x00101250 is
  executing`.
- Sem erro depois: pad ok (DS2 Config Finished), sem erro de
  audsrv, `host:` definido (fopen de chunk falha rapido),
  memory cards UNFORMATTED (save com X falha, esperado).
- CRTC: `NTSC 640x448 Interlaced (FIELD)` — nosso framebuffer
  era 512x448 e nenhuma mudanca de CRTC foi logada apos o ELF.
- Fim do log: `PerfLog: 59.3 fps | EE 68% GS 8% VU 0% GPU 8%`,
  frame 1807. **Conclusao: o ELF nao travou** — roda o loop a
  ~59 fps; o que desenhamos nao aparece (tela preta) ou desenha
  fora da area visivel. Execucao no alvo esta provada; cena
  visivel, nao.

### Correcao diagnostica aplicada (a provar na proxima foto)

1. `SCREEN_W` 512 -> **640** (640x448, largura padrao dos
   samples cube/teapot/texture do PS2SDK), alinhando
   framebuffer, `graph_initialize` e
   `graph_set_framebuffer_filtered` ao CRTC NTSC 640x448.
2. Etapa 1 do boot = **vermelho solido de tela cheia por ~2 s**
   (clear + flip puro, sem cena): se nem isso aparecer, o
   problema e modo de video/display; se aparecer, esta nos
   pacotes da cena/overlay.
3. Cada etapa pinta a **tela inteira de cor forte distinta**
   (vermelho, laranja, amarelo, verde, ciano, azul, magenta,
   branco) e segura ~0,5 s — antes passavam 1 frame cada.
4. Clear da cena bem visivel (azul medio 32,80,160) em vez do
   azul-quase-preto do fog: fundo azul sem cena separa
   "apresenta mas nao desenha" de "nada apresenta".

Nenhuma causa declarada ainda: a sequencia de cores na foto/
video do Maicon e a prova que separa as hipoteses.

### Rodada 2026-12-30 (noite): variantes de apresentacao + audio + auditoria

Foto nova do Maicon: tela preta persiste na ISO 640x448
(overlay ARMSX2: 640x448 NTSC Interlaced Field, EE 61,2%,
GS 14,9%, VU 0,0%, GPU 8,1%, Speed 100%). Nem vermelho nem
cores por etapa apresentaram. Referencia trazida por ele
(ProjectLiberty, estudo de conceito sem copia): framebuffer
512x448 16-bit, depth 24-bit, layout fixo de VRAM, espera
vblank e desenha a lista anterior a 30 fps — 512 de largura
funciona la; largura nao e o problema.

Diagnostico minimo novo, antes de qualquer cena/pad/VU1/audio:
duas variantes single buffer em sequencia, clear solido
redesenhado a cada frame, ordem do sample teapot (send ->
vsync -> draw_wait_finish -> set_framebuffer_filtered), fundo
do merge magenta:
- A vermelho ~3 s: estilo sample, 640x512, fb 32-bit, depth 32.
- B verde ~3 s: estilo referencia, 512x448, fb 16-bit
  (GS_PSM_16), depth 24-bit (GS_ZBUF_24), VRAM sequencial
  desde o bloco 0.
Leitura: vermelho = variante sample apresenta; verde =
variante referencia apresenta; magenta = so o merge; preto =
nem merge (modo/display/registradores). Depois as etapas
coloridas e a cena 640x512. Nenhuma causa declarada sem a
foto/relato dele.

Audio (silencio): auditoria contra o sample playwav e o
binario do audsrv.irx achou bug deterministico nosso: ring de
9400 bytes a 22050/16/estereo e o gate antigo exigia
available() >= 35280 — nenhum byte era enfileirado. Corrigido
com feeder nao-bloqueante em chunks de 2048, retornos
registrados no overlay (L/M/R/I/F/V, AV/S/E) e beep curto
distinto subindo de tom por etapa do boot (440..1320 Hz).
Prova continua sendo ele ouvir/fotografar os numeros.

VU1: RGBAQ era gravado em float (byte baixo zero = cubo preto
se executasse); corrigido para inteiro. VU 0% e esperado para
36 vertices (~0,05% do frame). Overlay ganhou contadores
VUF/CPUF/REJ e TEX 4BPP/RGBA. Equivalencia VU1xCPU nao
declarada sem prova no alvo.

Textura: leitor .mgtx no nucleo C (499 checks + prova cruzada
C x Python), checker procedural quantizado 4bpp, empacotado
.mgtx em memoria, relido pelo parser e enviado como
PSMT4+CLUT com fallback RGBA32.

Auditoria externa (GPT) verificada item a item: P0 save
mcWrite sem conferir retorno (confirmado/corrigido), arena
overflow (confirmado/corrigido), vram overflow (confirmado/
corrigido); P1 clipping near/far (confirmado/implementado e
ligado no emissor), camera invalida (confirmado/corrigido),
heap A* 2x sem garantia (risco confirmado, 4x+1 com prova e
guarda), animation ossos (confirmado/corrigido), mesh
transform silencioso (confirmado/corrigido), chunk_cache pin
overflow (confirmado/corrigido); medios refutados com
evidencia: audio ring sem concorrencia no uso atual,
render_queue qsort ~0,17 ms cheio (~1% do frame).

## Prova local PCSX2 (2026-12-30) — tela acendeu

Bisect local com screenshot (PCSX2 headless, renderer software e
OpenGL; BIOS local do dono, nunca no repo/ISO). Controle: samples
draw/cube, draw/teapot e draw/vu1 do PS2SDK apresentam no mesmo
ambiente. Causas provadas da tela preta, cada uma com mínimo
vermelho/preto:

1. `draw_setup_environment` repetido por frame mata a
   apresentação. Correção: setup uma vez no init +
   `draw_framebuffer` por frame/pacote.
2. Inicializar VIF1 sem completar nenhuma transferência trava o
   caminho GIF. Correção: packet2 com end-tag + wait logo após
   init do VIF1.
3. Upload de textura (`draw_texture_transfer`) gera tags de DMA
   chain; enviar com `send_normal` trava. Correção:
   `dma_channel_send_chain` na transferência, pacote normal
   separado p/ texturebuffer/finish.
4. `audsrv` embutido via `SifExecModuleBuffer` nunca registra o
   servidor RPC e `audsrv_init()` trava. Correção: carregar
   `cdrom0:\AUDSRV.IRX;1` (a ISO leva o .irx via
   `make_iso.py --extra`), fallback host:/mass:; sem módulo, sem
   áudio e sem travar.

Resultado: variantes A (vermelho) e B (verde), 8 etapas de boot e
cena visível com overlay (FPS 30, AUD OK). Se no ARMSX2 ainda der
preto com esta ISO: apagar ISO antiga dos Downloads, Fast Boot
ligado, renderer OpenGL ou Automatic, e mandar log novo (o
tamanho do ELF no log confirma a versão).

## Atualização 2026-12-30 — cena visível no ARMSX2 e chunk do disco

A foto do Maicon (17:28) provou a cena do carrinho no ARMSX2:
FPS 30, MS 18,0, AUD OK, VU1 executando (VUF 259). O defeito
da foto (triângulos longos atravessando a tela) era coordenada
GS fora da tela estourando o cast; corrigido com clipping de
frustum nos 6 planos em todos os emissores + clamp final.
A ISO atual leva `AUDSRV.IRX;1` (áudio SPU2 via IOP) e
`CHUNK0.MGC;1` (chunk `.mgck` real lido no boot da cena,
overlay `CHK CD`, desenhado e colidindo). Select alterna
overlay: debug → HUD mínimo (modo foto) → desligado.
Checklist novo: contagem/GO, checkpoints, motor/batida
audíveis, cone derrubando, câmera sem atravessar prédio e
nenhum triângulo atravessando a tela.

### Se ainda nao listar no OPL (2026-12-31, segunda vez)

Conferido no codigo-fonte do OPL (`src/supportbase.c`): ISO com
nome antigo `MGES_001.00.<TITULO>.iso` dentro de `CD/` lista **so
pelo nome** (`isValidIsoName`), sem abrir a imagem. Logo, se nao
lista, a causa esta fora da ISO: pasta errada (DVD em vez de CD,
ou fora da raiz/prefixo), dispositivo nao ativado, lista errada
(USB x SMB x MX4SIO), cache `games.bin` velho dentro de CD/DVD,
arquivo renomeado no download (ex.: `... (1).iso`) ou fragmentacao.

Pacote pronto p/ copiar (metodo A + plano B USBExtreme):

```sh
python3 tools/make_opl_package.py <iso> <pasta_saida>
# gera CD/MGES_001.00.MGEPS2.iso, ALTERNATIVO-UL/ul.cfg +
# ul.<CRC>.MGES_001.00.00 (CRC USBA_crc32 do OPL) e LEIA-ME-OPL.txt
```

Plano B: conteudo de `ALTERNATIVO-UL` na **raiz** do pendrive --
o OPL lista pelo `ul.cfg` (`sbReadList`), caminho diferente do
scan de ISO. Nao sobrescrever um `ul.cfg` existente do usuario.
