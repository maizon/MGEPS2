# Análise da referência — replicar melhor, sem copiar

Referência estudada em 2026-12-30: `projectlibertyps2/ProjectLiberty-PS2-Builder`
(README público, r88). Estudamos **conceitos e capacidades**, nunca código,
formatos, textos ou assets. A MGEPS2 é escrita do zero.

## O que a referência prova ser possível no PS2

- Engine própria em C com PS2SDK + microprograma VU1, rodando em PS2 real
  via OPL e em PCSX2, dentro de 32 MB de RAM e 4 MB de VRAM.
- Cidade aberta em chunks de 32 m com streaming enquanto o jogador se move,
  LOD simplificado ao longe e fog escondendo o fim da cidade.
- Interiores que substituem a cidade na memória, veículos com dano e
  dirigibilidade, pedestres, polícia, armas, missões, cutscenes, rádio,
  HUD/radar/mapa, save em memory card, 4:3 e 16:9.
- Alvo de 30 fps não travado; no emulador, média de 29,7–30 fps em rotas
  de trânsito e 23 fps na missão mais pesada citada. Sem medição de fps
  em console real publicada — esse é um buraco que a MGEPS2 fecha com o
  profiler na tela e benchmark no alvo.
- Gargalo declarado: velocidade de leitura (~1 MB/s via USB), antes de
  CPU ou GS. Chunk atrasado é o defeito visual dominante.

## Onde a MGEPS2 replica melhor (os extras)

1. **Perfis de streaming por mídia** (USB/SMB/HDD): raio de detalhe e
   prioridade ajustados à velocidade real da mídia, em vez de um ajuste só.
2. **Mipmap seletivo** nas texturas próximas, contra o serrilhado de longe.
3. **Profiler na tela** com orçamento de frame (núcleo já existe e testado).
4. **Conversor com relatório de orçamento**: avisa RAM/VRAM por chunk antes
   de gerar, usando o mesmo alocador de VRAM da engine (já testado).
5. **Prova ECC por fase**: testes, benchmark sem regressão e medição no
   alvo antes de qualquer capacidade virar "pronta".
6. **Sem depender de jogo comercial**: formatos e conteúdo próprios; a
   engine se prova com geometria de teste gerada por código.

## O que não fazemos

- Não copiar código, formatos internos, nomes ou assets da referência.
- Não converter conteúdo de nenhum jogo comercial.
- Não declarar paridade sem prova medida no PS2/PCSX2.

## Apresentacao: comparacao 2026-12-30 (conceito, sem copia)

Referencia (TECHNICAL.md publico): framebuffer 512x448
16-bit em dois buffers com layout fixo de VRAM em blocos,
depth 24-bit, duas command lists, espera vblank e desenha a
lista anterior, alvo 30 fps. Nosso caminho: libgraph/libdraw
do PS2SDK, framebuffer 32-bit alocado por graph_vram_allocate,
double buffer com flip apos vsync. Como 512 apresenta la,
largura nao explica nossa tela preta no ARMSX2; candidatas:
PSM 16 vs 32, layout de VRAM, interlace/field e registradores
de display, alpha/merge, ordem flip/vsync. Diagnostico no
boot roda as duas variantes em sequencia (640x512/32 vermelho,
512x448/16+depth24 verde) para a foto do Maicon separar.
Nenhum codigo/texto da referencia foi copiado; so o conceito
de formato de framebuffer/depth/layout.
