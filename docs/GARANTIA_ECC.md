# MGEPS2 — garantia ECC (método, não milagre)

Ordem do Maicon: usar ECC e garantir. O que dá para garantir de verdade é
o **método**: nenhuma capacidade é declarada pronta sem prova. O que não
dá para garantir antes de medir no hardware é fps/visual final — quem
promete isso sem teste está inventando.

Skills ECC aplicadas: `verification-loop` (build/teste/review antes de
declarar pronto), `benchmark` (linha de base e regressão) e
`delivery-gate` (nada fecha sem checagem mecânica).

## Escopo atual

**Só engine. Sem assets, sem mundo, sem jogo por enquanto.**
Assets e conteúdo entram depois que a engine provar capacidade com
geometria de teste gerada por código.

## Portões de qualidade (toda entrega)

1. **Build limpo** — compila com `-Wall -Wextra -Werror`, zero warning.
2. **Testes verdes** — `make test` passa; teste novo para cada sistema novo.
3. **Benchmark registrado** — tempo de frame, RAM, VRAM e fila de
   streaming medidos e anotados; regressão acima de 5% bloqueia.
4. **Prova no alvo** — capacidade de PS2 só conta rodando em PCSX2 com
   HostFS e, quando possível, no PS2 real via OPL. PC não prova PS2.
5. **Sem cópia** — código, formato e asset próprios; conceito estudado,
   implementação nossa.
6. **Relatório honesto** — cada entrega diz o que passou, o que falhou e
   o que ainda não foi provado, com número literal.

## Critério de paridade (capacidade igual e um pouco mais)

Cada subsistema só entra como ✅ em `CAPACIDADES.md` quando:

| Subsistema | Prova exigida |
| --- | --- |
| Renderer VU1/GS | cena de teste a 30 fps medidos, sem asset externo |
| Streaming | chunks entrando/saindo a 1 MB/s simulado sem travar o frame |
| LOD/culling | contagem de triângulos desenhados vs. total, registrada |
| Colisão | personagem de teste atravessando o mapa sem cair nem prender |
| Animação | esqueleto de teste animando a 30 fps |
| Veículo/física | caixa com rodas dirigível, dano e farol de teste |
| Áudio | efeito + stream tocando sem engasgar o streaming do mundo |
| Save/HUD/menus | salvar, desligar, carregar e conferir estado |

Extras além da paridade (perfis USB/SMB/HDD, mipmap seletivo, profiler,
relatório de orçamento) seguem a mesma regra: só contam com medição.

## Estado da garantia hoje

- Núcleo v0.1: build limpo ✅ · testes ✅ · benchmark de PC pendente de
  registro formal · prova no PS2 ❌ (fase 2)
- Portanto: **capacidade atual ≈ 5%**, meta 100% + extras, sem atalho.
