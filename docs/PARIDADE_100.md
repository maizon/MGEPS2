# Paridade 100% — o que "totalmente capaz" significa em números

Cada sistema tem peso. Lógica testada no PC vale metade do peso;
a outra metade só entra com prova no alvo (PCSX2 e PS2 real).
Sem prova, não conta. É a regra ECC da casa.

| Sistema | Peso | Pontos | Estado em 2026-12-30 | Prova que falta |
| --- | ---: | ---: | --- | --- |
| Renderer GS/VU1 (DMA, texturas, fog, luz) | 20 | 16,0 | ELF double buffer, cubo texturizado, VU1 ligado ao ELF (fallback CPU, só compilando), batching por material/textura + cull por distância + transparentes longe→perto testados, malha genérica (caixa/cilindro) e transform+fog por vértice testados, mundo procedural com pedestres/veículo/torre no ELF, partículas/dia-noite/cache de textura, frustum culling por prédio com contador DRAW/CULL no ELF, boot com estágios visíveis; log ARMSX2 2026-12-30: ELF executando a 59,3 fps no alvo (EE 68%, GS 8%, VU 0%) mas tela preta = apresentação, não trava; correção diagnóstica 640×448 + etapas coloridas tela cheia (vermelho 2 s) aguardando foto; texquant (median-cut 4bpp/8bpp, 52 checks) e visgrid (oclusão conservadora, 262 checks, cidade 100 prédios: desenha 3) testados e ligados ao ELF; leitor .mgtx C (499 checks + cruzada C×Python) com textura 4bpp via CLUT no ELF (fallback RGBA), clipping near/far ligado no emissor, RGBAQ VU1 corrigido (float→inteiro), variantes mínimas de apresentação 640x512/32 e 512x448/16+depth24 aguardando foto; modelo de referência VU1 em C comparado ao CPU no host (31.566 checks, erro x/y 0 px, z 3 contagens — equivalência numérica, não prova no alvo), clipping genérico Sutherland-Hodgman + command lists duplas com troca só no vblank testados (268 checks, ainda não ligados aos emissores/DMA do ELF) | VU1 executando no PCSX2/PS2, fps medido |
| Streaming de mundo (chunks, LOD, mídia) | 15 | 7,5 | Formato .mgck + checksum, perfis USB/SMB/HDD (SMB honesto: 2,75 MiB/s, raio 110 m), cache LRU com pinned + prefetch preditivo + scheduler por frame testados (simulação 200 chunks: misses após warmup 1330→0), leitura de chunk no ELF (host:/mass:), lógica FMV no orçamento SMB; simulação longa 540 s/9,12 km sem miss/stall pós-warmup a 12-24 m/s, penhasco medido a 72 m/s (teoria 69,8), teleporte recupera em 4,8 s; modelo executável FMV/IPU (orçamento/estados, não decoder) 720x480@30 sync exato 60 s | Leitura real no alvo via SMB sem travar o frame |
| Colisão e física | 10 | 6,5 | AABB/esfera/raio, personagem com pulo/parede/natação testados, colisão ativa da câmera com prédios no ELF (só compilando) | Colisão em cena no alvo |
| Entidades e IA (pedestres, tráfego, polícia) | 10 | 5,0 | Pool, A* com heap, agente, pedestre, VM de missões, desvio de obstáculos dinâmicos (prédio/veículo em movimento) testado sem colidir, pedestres desviando no ELF | Agentes em cena no alvo, polícia |
| Animação (esqueleto, skinning, blend) | 8 | 4,0 | Quaternion/slerp, pose blend, skinning CPU e ciclo de caminhada procedural (11 ossos) testados; personagem articulado andando no ELF | Personagem animado no alvo |
| Veículos (dirigibilidade, dano) | 8 | 6,0 | Arcade completo: drift, dano por zona, peças, entrar/dirigir/sair testados; Triângulo entra/dirige no ELF | Veículo dirigível no alvo |
| Áudio (streaming, SFX, rádio) | 6 | 5,0 | Mixer 16 canais com prioridade/roubo + ring + stream pump testados; audsrv/SPU2 ligado ao ELF (tom gerado, melhor esforço, só compilando) | Som tocando no alvo |
| Câmera e culling | 5 | 4,0 | Matrizes, frustum, projeção — usados no ELF | Câmera livre no alvo |
| Memória e VRAM | 5 | 2,5 | Arena + alocador de VRAM testados | Orçamento em cena real |
| Input | 4 | 2,0 | Estado abstrato + pad no ELF (não provado) | DualShock lido no alvo |
| Ferramentas (conversor + orçamento) | 5 | 5,0 | chunk_tool gera/valida .mgck (check estrutural: índices/NaN/seções), converte OBJ, --budget com limites configuráveis e saída de erro, --report de cena com streaming por mídia; 12 testes Python + prova cruzada C×Python, make_iso.py (ISO9660 só stdlib, 135 verificações) — ISO deu boot e executou no ARMSX2; texture_tool.py PPM/PGM→.mgtx 4bpp/8bpp/rgba32 com --check/--report VRAM+erro (12 testes) | Leitor .mgtx no C; cena apresentando no alvo |
| HUD, menus e save | 4 | 3,0 | Layout, radar, menu, save v1 + estado do mundo completo (900 B, entidades/inventário/veículo, slots rotativos, corrupção rejeitada) testados; profiler na tela no ELF (só compilando) | Overlay e memory card provados no alvo |

**Total honesto: ~66,5%** (66,5 pontos; era 59,5). Prova de alvo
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
