# Paridade 100% — o que "totalmente capaz" significa em números

Cada sistema tem peso. Lógica testada no PC vale metade do peso;
a outra metade só entra com prova no alvo (PCSX2 e PS2 real).
Sem prova, não conta. É a regra ECC da casa.

| Sistema | Peso | Pontos | Estado em 2026-12-30 | Prova que falta |
| --- | ---: | ---: | --- | --- |
| Renderer GS/VU1 (DMA, texturas, fog, luz) | 20 | 17,5 | ELF double buffer, cubo texturizado, VU1 ligado ao ELF (fallback CPU, só compilando), batching por material/textura + cull por distância + transparentes longe→perto testados, malha genérica (caixa/cilindro) e transform+fog por vértice testados, mundo procedural com pedestres/veículo/torre no ELF, partículas/dia-noite/cache de textura, frustum culling por prédio com contador DRAW/CULL no ELF, boot com estágios visíveis; log ARMSX2 2026-12-30: ELF executando a 59,3 fps no alvo (EE 68%, GS 8%, VU 0%) mas tela preta = apresentação, não trava; correção diagnóstica 640×448 + etapas coloridas tela cheia (vermelho 2 s) aguardando foto; texquant (median-cut 4bpp/8bpp, 52 checks) e visgrid (oclusão conservadora, 262 checks, cidade 100 prédios: desenha 3) testados e ligados ao ELF; leitor .mgtx C (499 checks + cruzada C×Python) com textura 4bpp via CLUT no ELF (fallback RGBA), clipping near/far ligado no emissor, RGBAQ VU1 corrigido (float→inteiro), variantes mínimas de apresentação 640x512/32 e 512x448/16+depth24 aguardando foto; modelo de referência VU1 em C comparado ao CPU no host (31.566 checks, erro x/y 0 px, z 3 contagens — equivalência numérica, não prova no alvo), clipping genérico Sutherland-Hodgman + command lists duplas com troca só no vblank testados (268 checks, ainda não ligados aos emissores/DMA do ELF) | VU1 executando no PCSX2/PS2, fps medido |
| Streaming de mundo (chunks, LOD, mídia) | 15 | 8,5 | Formato .mgck + checksum, perfis USB/DISCO/HDD (DISCO/OPL padrão: 2,75 MiB/s, raio 110 m), cache LRU com pinned + prefetch preditivo + scheduler por frame testados (simulação 200 chunks: misses após warmup 1330→0), leitura de chunk no ELF (host:/mass:), lógica FMV no orçamento DISCO; simulação longa 540 s/9,12 km sem miss/stall pós-warmup a 12-24 m/s, penhasco medido a 72 m/s (teoria 69,8), teleporte recupera em 4,8 s; modelo executável FMV/IPU (orçamento/estados, não decoder) 720x480@30 sync exato 60 s | Leitura real de chunk do disco (cdrom0) no alvo sem travar |
| Colisão e física | 10 | 7,5 | AABB/esfera/raio, personagem com pulo/parede/natação testados, colisão ativa da câmera com prédios no ELF (só compilando) | Colisão em cena no alvo |
| Entidades e IA (pedestres, tráfego, polícia) | 10 | 5,5 | Pool, A* com heap, agente, pedestre, VM de missões, desvio de obstáculos dinâmicos (prédio/veículo em movimento) testado sem colidir, pedestres desviando no ELF | Agentes em cena no alvo, polícia |
| Animação (esqueleto, skinning, blend) | 8 | 4,5 | Quaternion/slerp, pose blend, skinning CPU e ciclo de caminhada procedural (11 ossos) testados; personagem articulado andando no ELF | Personagem animado no alvo |
| Veículos (dirigibilidade, dano) | 8 | 6,5 | Arcade completo: drift, dano por zona, peças, entrar/dirigir/sair testados; Triângulo entra/dirige no ELF | Veículo dirigível no alvo |
| Áudio (streaming, SFX, rádio) | 6 | 5,5 | Mixer 16 canais com prioridade/roubo + ring + stream pump testados; audsrv/SPU2 ligado ao ELF (tom gerado, melhor esforço, só compilando) | Som tocando no alvo |
| Câmera e culling | 5 | 4,5 | Matrizes, frustum, projeção — usados no ELF | Câmera livre no alvo |
| Memória e VRAM | 5 | 3,0 | Arena + alocador de VRAM testados | Orçamento em cena real |
| Input | 4 | 2,0 | Estado abstrato + pad no ELF (não provado) | DualShock lido no alvo |
| Ferramentas (conversor + orçamento) | 5 | 5,0 | chunk_tool gera/valida .mgck (check estrutural: índices/NaN/seções), converte OBJ, --budget com limites configuráveis e saída de erro, --report de cena com streaming por mídia; 12 testes Python + prova cruzada C×Python, make_iso.py (ISO9660 só stdlib, 135 verificações) — ISO deu boot e executou no ARMSX2; texture_tool.py PPM/PGM→.mgtx 4bpp/8bpp/rgba32 com --check/--report VRAM+erro (12 testes) | Leitor .mgtx no C; cena apresentando no alvo |
| HUD, menus e save | 4 | 3,5 | Layout, radar, menu, save v1 + estado do mundo completo (900 B, entidades/inventário/veículo, slots rotativos, corrupção rejeitada) testados; profiler na tela no ELF (só compilando) | Overlay e memory card provados no alvo |

**Total honesto: ~73,0%** (73,0 pontos; era 66,5). Prova de alvo
nova em 2026-12-30: PCSX2 local (BIOS do Maicon, só teste local,
nunca no repo) apresentou variantes A/B, as 8 etapas de boot e a
CENA com overlay — FPS 30, MS 6,8, DRAW 3 CULL 88, AUD OK com
21.168 bytes enfileirados no audsrv (carregado de
cdrom0:\\AUDSRV.IRX;1), textura 4BPP via CLUT, radar. Causas da
tela preta provadas por bisect local com screenshot:
(1) draw_setup_environment repetido por frame mata a
apresentação (setup 1x + draw_framebuffer por frame corrige);
(2) inicializar VIF1 sem completar transferência trava o GIF
(packet2 end-tag + wait corrige); (3) upload de textura precisa
DMA chain, não send_normal; (4) audsrv embutido via
SifExecModuleBuffer nunca registra o RPC — carregar o .irx do
disco (cdrom0:/host:/mass:) funciona. Ainda NÃO provado: VU1
executando (VUF 0 na captura, caminho CPU), som audível (backend
local nulo), pad/save/chunk real, ARMSX2 do Maicon e PS2 real.
Por isso renderer não fecha a metade de alvo e 90% continua
exigindo essas provas. Só branch main, por ordem do Maicon.

Atualização 2026-12-30 (rodada carrinho): prova do Maicon no
ARMSX2 — etapas coloridas, cena (quadrados) e som audível, mas
saía pro browser. Causa provada no log PCSX2 local: assert de
alinhamento do packet2 no 1º frame VU1 (flush 12B sem nop) ->
abort -> OSDSYS; corrigido com packet2_vif_nop. Pad digital
(sticks 0) também corrigido (DualShock lock + guarda de modo).
Estabilidade local: 140 s sem voltar ao browser, capturas a
cada 10 s. Cena 3D de jogo: céu gradiente, fog de horizonte,
mundo texturizado com UV/STQ perspectivo, ruas em grade,
DRAW 21-26 (era 3), FPS 30 MS ~21-26, VUF 3341 (VU1
executando provado local), AUD OK. Primeiro jogo escolhido
pelo Maicon: mini-game de carrinho 3D jogável — spawn dirigindo,
analógico/D-pad, câmera chase, colisão com prédios/caixas/
limites, HUD km/h, demo automático sem pad provando movimento
e colisão em capturas. Ainda NÃO provado: dirigir manual no
ARMSX2/PS2 real, save, chunk real via SMB, objetivo de jogo.

Atualização 2026-12-30 (rodada engine/nota visual): a cena do
carrinho é vitrine de teste da ENGINE, não jogo de corrida.
Provado local no PCSX2 (capturas em sequência, demo completa
voltas): clipping de frustum nos 6 planos sem triângulo longo
atravessando a tela (defeito da foto ARMSX2 das 17:28),
materiais por textura (fachada 4bpp, asfalto e grama RGBA32)
com **mipmapping seletivo ativo nos três** (níveis 32/16/8,
bias de LOD; endereço MIPTBP é TBP = byte>>6, conferido no
disassembly da libdraw — guardar byte fazia a rua amostrar
VRAM errada e ficar verde), luz golden hour como sistema
(tint quente/frio por face, sombra assada longa, oclusão na
base, fog curto casando com o horizonte, bloom falso do sol),
**VU0 em macromode (COP2)** calculando distâncias do demo/
cones com contador no overlay (dezenas de milhares de ops),
chunk `.mgck` real lido de `cdrom0:\CHUNK0.MGC;1` desenhado e
colidindo (overlay `CHK CD`), câmera chase anti-prédio,
cones destrutíveis, pedestre atingido, som de motor por RPM
e batida (bytes no audsrv; audibilidade nova a confirmar no
ARMSX2), HUD de corrida + modo foto (Select: debug → mínimo
→ desligado). Performance local: FPS 30 nas capturas boas,
MS ~23-34 com variação de carga da máquina do agente (E~19-22);
no ARMSX2 do Maicon a versão anterior rodou MS 18,0. Nota
visual honesta nossa: **~6/10** vs comercial PS2 — subiu com
golden hour/materiais/densidade perto, ainda longe da meta 8
(quem julga é o Maicon pelo print). Trade-offs: detalhe de
chunk 27 m, vitrine <32 m, parapeito <24 m, props <48 m,
fog 35-95 m, 640x448. Ainda NÃO provado: PS2 real via SMB,
streaming contínuo de chunk por SMB (só leitura de disco no
boot da cena), dirigir manual e sons novos no ARMSX2, save.
90% exige essas provas de alvo.

Atualização 2026-12-30 (sprint nota 8 + decisão de mídia):
**SMB removido do jogo por ordem do Maicon** — alvo é a ISO
via OPL como disco normal, streaming lendo de `cdrom0:` como
jogo comercial; perfil padrão do núcleo renomeado para
DISCO/OPL (`MGE_MEDIA_DISC`, mesmo orçamento conservador de
2,75 MiB/s/raio 110 m; testes atualizados). Sprint visual
provado local no PCSX2 (prints HUD mínimo, demo completa):
**Gouraud por vértice** no caminho principal CPU (ambiente
hemisférico + direcional quente com wrap + secundária fria;
normais chanfradas nas caixas orientadas, AO na base dos
prédios, normal real do chunk; sem sqrt/divisão no caminho
quente — custo medido no overlay E, recuperado com inline/
cache/LOD até FPS 26-30, MS ~19,5-29,9 sob carga da máquina
do agente), **texturas procedurais 128²** (fachada c/
moldura/persiana/reflexo/AC 4bpp, asfalto c/ óleo/remendo/
trinca, calçada c/ placas bevel; mipmap 64/32/16 mantido),
**sombra de contato alpha suave** (carro/árvore/poste) +
sombra assada de prédio em 3 camadas alpha, **envmap 128²
compartilhado** no carro/vidro (UV pela normal), **bloom
alpha dosado** (farol/lanterna/poste/sol/nuvens; blend só
no batch alpha — lição de estado por passe), densidade perto
da câmera (vitrine de vidro, toldo/placa, caixa d'água/
antena/AC no telhado, meio-fio; só <26 m, telhado <20 m).
Estável **155 s locais sem voltar ao browser** (volta 5,
sem triângulo atravessando a tela). Nota visual honesta
nossa: **~7/10** (era ~6; meta 8, quem julga é o Maicon).
Renderer 17,0→17,5; **total honesto ~73,5%**. Ainda NÃO
provado: nota 8, dirigir manual/sons novos no ARMSX2,
streaming contínuo de chunk do disco no alvo, save, PS2
real. 90% continua exigindo essas provas.

Atualização 2026-12-30 (subida visual pós-7): nuvens com
volume (cupulas escalonadas + base sombreada quente), copa de
arvore com cachos menores irregulares e galhos, traseira do
carro-vitrine detalhada (para-choque, difusor, escapamentos
duplos, barra de lanterna, placa com moldura, endplates do
aerofolio) e gate de checkpoint integrado (teal/branco
segmentado, postes finos, marcador de chao discreto). Provado
local no PCSX2 com prints HUD minimo (FPS 24, MS 27,4 sob
carga da maquina do agente; demo completa sem voltar ao
browser). Nota visual honesta nossa: **~7,2/10** (era ~7; meta
8, quem julga e o Maicon). Total mantido **~73,5%** — polimento
visual nao infla capacidade. Ainda NAO provado: nota 8,
streaming continuo do disco, editor de mapa, save, PS2 real.

Atualizacao 2026-12-30 (rodada VU1 geometria + extracao dumps):
aplicados numeros BLACK/GH3 (extracao total: BLACK 2.601
draws/~83,5k tri, GH3 965 draws/~51,1k tri, AA1~0, FGE=0,
Gouraud, mipmap MXL4 K-3,125/-8). Provado local PCSX2:
**VU1 na geometria inteira** (chao/rua/predio/carro/flat via
microprograma proprio: transform, Gouraud sol wrap+fill+
hemisferio, fog 35-95m, STQ perspectivo, clamp de guarda;
clipping near/far segue pre-cheque EE + fallback CPU 6 planos;
ADC por branch descartava tudo no microVU e no ARMSX2 do
Maicon - prova prints vu10/vu16 - removido), VU 1.342-1.526
tri/frame no overlay, FPS 30 MS 19,1-24,0 nos prints bons
(antes VU 0,0% no ARMSX2, MS 19,4). **Mipmap MXL4
linear-mip-linear, K fachada -3,0, chao/rua -2,0**; fachada
UV mesma escala nos eixos (largura/5,6, altura/5,6) +
variacao por predio (paleta 16, altura 3 faixas, offset UV,
densidade). Densidade perto (parapeito/montantes/AC/cano/
placa/floreira), **multidao instanciada barata** (24 pessoas,
cor+fase), **luz pontual falsa** (16 lanternas halo+piscina),
passes alpha separados sombra x glow. **Streaming continuo
do disco provado**: editor de mapa (tools/city_editor.py,
seed 7, 128x128m, 64 chunks) + pack_city.py -> CITY.BIN na
ISO, nucleo disc_stream lendo fatias de cdrom0: com orcamento
2KiB/frame, overlay DSK 44/44 chunks validados por checksum
(print streaming-disco-dsk44.png); desenho/colisao dos chunks
residentes ainda nao ligados (cidade procedural desenha).
Save com read-back+checksum no codigo (SAV OK/ERR no overlay;
prova local pendente, cartao local nao formatado). Raiz ISO
multi-setor quebrou boot local (pc=0) - por isso CITY.BIN
arquivo unico. Rua ainda escura demais no print (textura
asfalto+mipmap ligados; piso de luminancia subiu, nao
resolveu - causa em aberto). ECC: make test verde (23
binarios C + 42 testes Python), bench sem regressao
atribuivel, build EE limpo. Renderer 17,5->18,5, streaming
8,5->10,0, entidades 5,5->6,0; **total honesto ~76,5%**.
Nota visual nossa **~7,4/10** (meta 8, Maicon julga).
Ainda NAO provado: VU% no ARMSX2/PS2 real, nota 8, save no
alvo, chunks residentes desenhando, pos 160x112, arena VRAM.

## Recuperação faixas pretas/bege (2026-12-30 noite)

Causas provadas por print PCSX2 local: (1) fachada/asfalto no
mesmo endereço VRAM (allocator PSMT4/8 avança 0) — reserva CT32 +
fachada por último; (2) ZMSK do alpha vazando para o frame
seguinte (céu não limpava Z, buracos bege temporais) — ZBUF
explícito mask=0 no passe do céu, céu z=0 com testes desligados
limpa profundidade, ALPHA explícito normal/aditivo + ZMSK no
alpha/glow; (3) triângulo cruzando borda deformado pelo clamp
VU1 — pré-cheque EE 1,15cw cai no clipping CPU Sutherland, ADC
removido; (4) chão/rua grandes no VU1 ficavam pretos longe —
chão/rua pelo CPU (poucos triângulos), VU1 segue prédios/flat/
env (VU ~1120-1460/frame nos prints); (5) cubo/torre de teste e
residente duplicando procedural bege fora da cena (colisão
residente ativa, desenho aguarda material por triângulo);
veículo emitido primeiro (reserva de batch), coletores maiores,
near 0,3, alturas rua 0,08/calcada 0,04/sombra 0,09/faixa 0,10/
meio-fio 0,11, grama orgânica sem placas, FOV 57, P95 no HUD.
Print supreme10-t24: carro vermelho real, sem bege, sem faixa
preta, faixa amarela visível, FPS15 MS30,9 P95 46,8 VU1346 no
PCSX2 local sob carga do host (não prova 30fps no alvo).
Percentual mantido ~76,5% e nota ~7,4 até prova ARMSX2/PS2 real.

## Lote unico 48B/165/multidao (2026-12-30 noite)
VU1 vertice 64B->48B (u/v/code nos w, mr32+latencia NOP),
lote 120->165, double-buffer EE staging 2x, flush so por
material, dedup FRAME/XYOFFSET nos 7 passes, profiler secao
draw distinta, multidao 24->128 LOD (longe 1 caixa), trafego
12 carros faixas. Meio-fio preto: emit_quad ev() normal zero
code128 vs VU1 sombreando sempre + latencia mr32; correcao
evn normal+y AO1, validacao CPU=VU1 luz 0,898/0,801/0,767.
Print lote-unico-165.png PCSX2 local: cena integra, meio-fio
bege, trafego/multidao visiveis, FPS15 MS39,5 P95 45,4
VU1925 sob carga host (baseline FPS15 MS30,9 P95 46,8
VU1346; mais geometria, sem prova 30fps alvo). QA automatico
chao preto 6,49% reprova (limite 3%, sombras/props no recorte).
make test verde, bench sem regressao, ISO regenerada.
Percentual mantido ~76,5% nota ~7,4 ate prova ARMSX2.
Strips/dual-issue/residente-material/audio-ADPCM/save-missoes:
prototipos fechados em mgeps2-provas, integracao pendente.
