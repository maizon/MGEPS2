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
python3 tools/make_iso.py build/mgeps2.elf mgeps2.iso
# variante PAL (o padrão é NTSC):
python3 tools/make_iso.py build/mgeps2.elf mgeps2.iso --vmode PAL
```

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

## OPL via SMB (PS2 real)

1. No compartilhamento SMB que o OPL já usa, coloque a ISO dentro da
   pasta **`DVD`** na raiz do share.
2. O nome do arquivo pode ser qualquer um com extensão `.iso`
   (ex.: `mgeps2.iso`); quem manda é o `SYSTEM.CNF` de dentro da ISO,
   que aponta para `MGES_001.00;1`.
3. No OPL, abra a lista de jogos SMB e inicie a ISO. Se ela não
   aparecer na lista, confira se está mesmo em `DVD/` no share e
   atualize a lista do OPL.

Também aqui: caminho descrito, **boot ainda não provado** nesse alvo.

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
