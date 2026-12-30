# FMV e cutscenes — plano da MGEPS2

Cutscene tem dois caminhos, e a engine prepara os dois. Nenhum asset
existe ainda: isto é plano + lógica testável, não conteúdo.

## 1. FMV pré-renderizada (o caminho do gráfico absurdo)

A cena é renderizada no PC com qualidade moderna e o PS2 só toca o
vídeo pelo IPU (decodificador MPEG-2 do hardware, até 720x480).
É assim que jogos da época faziam cutscene muito acima do gameplay.

- Formato alvo: MPEG-2 (vídeo) + áudio PCM/ADPCM, mux próprio simples
  ou fluxo elementar lado a lado; decodificação via `libmpeg` do
  PS2SDK no alvo (prova só rodando no PCSX2/PS2 real).
- Orçamento SMB: o patrão roda via SMB, ~2,5–3 MB/s sustentados.
  FMV tem que caber com margem: alvo de projeto **<= 2,0 MB/s**
  somando vídeo+áudio (ex.: vídeo ~14 Mbps + áudio ~0,2 Mbps fica
  perto de 1,8 MB/s). O módulo `fmv` do núcleo escolhe a faixa de
  bitrate que cabe no orçamento da mídia e calcula buffer/skip.
- Buffer: pré-carregar alguns segundos antes de começar (o módulo
  calcula bytes por segundos de buffer) para o SMB não engasgar.
- Tamanho: via SMB não há limite prático de ISO; em disco, camada
  dupla (DVD9, ~8,5 GB) comporta horas de FMV. O limite real é
  bitrate de leitura, não capacidade.
- Skip: botão pula a cutscene; o estado do player (tocando, pausado,
  fim, erro) e o relógio de apresentação vivem no módulo `fmv`,
  testados no PC.

## 2. Cutscene em tempo real (na engine)

Cena fechada, sem streaming de mundo: todo o orçamento de RAM/VRAM e
de triângulos vai para poucos personagens, câmera cinematográfica,
luz assada e pós-efeitos simples. Melhor que a média da época pelas
ferramentas modernas de conversão, mas o teto continua sendo o
EE/GS de 2000 — sincero: não vira gráfico de hoje.

A VM de missões (`script`) já dispara eventos; a sequência de câmera
e diálogos entra como dados de missão quando houver jogo.

## O que falta provar no alvo

- `libmpeg`/IPU decodificando no PCSX2 e no PS2 real via SMB.
- Bitrate sustentado real da rede do patrão (medir, não estimar).
- Sincronia áudio/vídeo por minutos sem drift audível.

Até lá, FMV conta como lógica testada no PC: metade do peso, como
todo sistema da casa (ver `PARIDADE_100.md`).
